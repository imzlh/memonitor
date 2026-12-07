import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { fileURLToPath } from 'node:url';
import vm from 'node:vm';

const sourcePath = fileURLToPath(new URL('../src/window_tracker.cpp', import.meta.url));
const source = readFileSync(sourcePath, 'utf8');
const functionStart = source.indexOf('QString windowScript(');
assert.notEqual(functionStart, -1, 'windowScript function exists');
const literalStart = source.indexOf('return QStringLiteral(', functionStart);
const literalEnd = source.indexOf('.arg(serviceName, receiverPath, scriptName);', literalStart);
assert(literalStart > functionStart && literalEnd > literalStart, 'actual script literal is bounded');
const encodedStrings = source.slice(literalStart, literalEnd).match(/"(?:\\.|[^"\\])*"/g);
assert(encodedStrings?.length > 0, 'C++ script strings are present');
const script = encodedStrings.map(encoded => JSON.parse(encoded)).join('')
  .replaceAll('%1', 'org.memonitor.ScriptHarness')
  .replaceAll('%2', '/WindowList/Harness')
  .replaceAll('%3', 'memonitor-script-harness-fixture');

const baseline = () => ({
  pid: 321,
  caption: 'First window',
  resourceClass: 'application.fixture',
  resourceName: 'fixture-instance',
  desktopFileName: 'application.fixture.desktop',
  iconName: 'fixture-icon',
  skipTaskbar: false,
});

function createHarness(initialWindows = [baseline()]) {
  const calls = [];
  const timers = [];
  const state = { windows: initialWindows, receiverWindows: null, now: 100000 };
  class FakeTimer {
    constructor() {
      this.interval = 0;
      this.started = false;
      this.callback = null;
      this.timeout = { connect: callback => { this.callback = callback; } };
      timers.push(this);
    }
    start() { this.started = true; }
    stop() { this.started = false; }
    tick() {
      assert(this.started && this.callback, 'timer is connected and active');
      this.callback();
    }
  }
  const context = vm.createContext({
    workspace: { windowList: () => state.windows },
    QTimer: FakeTimer,
    Date: { now: () => state.now },
    callDBus(service, path, interfaceName, method, ...argumentsList) {
      if (method === 'NameHasOwner') {
        assert.equal(service, 'org.freedesktop.DBus');
        assert.equal(path, '/org/freedesktop/DBus');
        assert.equal(interfaceName, 'org.freedesktop.DBus');
        assert.equal(argumentsList.length, 2);
        assert.equal(argumentsList[0], 'org.memonitor.ScriptHarness');
        assert.equal(typeof argumentsList[1], 'function');
        calls.push({ method, callback: argumentsList[1] });
        return;
      }
      if (method === 'unloadScript') {
        assert.equal(service, 'org.kde.KWin');
        assert.equal(path, '/Scripting');
        assert.equal(interfaceName, 'org.kde.kwin.Scripting');
        assert.deepEqual(argumentsList, ['memonitor-script-harness-fixture']);
        calls.push({ method });
        return;
      }
      assert.equal(service, 'org.memonitor.ScriptHarness');
      assert.equal(path, '/WindowList/Harness');
      assert.equal(interfaceName, 'org.memonitor.WindowList');
      assert(['update', 'heartbeat'].includes(method), 'only supported methods are sent');
      if (method === 'heartbeat') {
        assert.equal(argumentsList.length, 1, 'heartbeats only contain a local completion callback');
        assert.equal(typeof argumentsList[0], 'function');
        calls.push({ method, callback: argumentsList[0], acknowledged: false });
        return;
      }
      assert.equal(argumentsList.length, 2, 'updates contain a JSON payload and completion callback');
      const [payload, callback] = argumentsList;
      assert.equal(typeof callback, 'function');
      calls.push({ method, payload: JSON.parse(payload), callback, accepted: false, acknowledged: false });
    },
  });
  new vm.Script(script, { filename: sourcePath + ':windowScript' }).runInContext(context, { timeout: 1000 });
  assert.equal(timers.length, 1);
  assert.equal(timers[0].interval, 2000);
  assert.equal(timers[0].started, true);
  return {
    calls,
    state,
    context,
    timers,
    tick() {
      const before = calls.length;
      timers[0].tick();
      const sent = calls.slice(before);
      const publications = sent.filter(call => ['update', 'heartbeat'].includes(call.method));
      assert.equal(publications.length, 1, 'one publication occurs per timer tick');
      assert(sent.length === 1 || (sent.length === 2 && sent[0].method === 'NameHasOwner'),
        'only an overdue owner check may accompany a publication');
      return publications[0];
    },
    accept(call = calls.at(-1)) {
      assert.equal(call.method, 'update');
      assert.equal(call.accepted, false);
      call.accepted = true;
      state.receiverWindows = structuredClone(call.payload);
    },
    acknowledge(call = calls.at(-1)) {
      if (call.method === 'update') {
        assert.equal(call.accepted, true, 'only receiver success can acknowledge an update');
      } else {
        assert.equal(call.method, 'heartbeat');
      }
      assert.equal(call.acknowledged, false);
      call.acknowledged = true;
      call.callback();
    },
    succeed(call = calls.at(-1)) {
      this.accept(call);
      this.acknowledge(call);
    },
  };
}

let scenarios = 0;
function verify(name, body) {
  body();
  scenarios += 1;
  console.log('PASS', name);
}

verify('initial update, successful acknowledgement, and repeated payload-free heartbeats', () => {
  const harness = createHarness();
  assert.equal(harness.calls.length, 1);
  assert.equal(harness.calls[0].method, 'update');
  assert.equal(harness.calls[0].payload[0].title, 'First window');
  harness.succeed();
  for (let heartbeatIndex = 0; heartbeatIndex < 4; heartbeatIndex += 1) {
    assert.equal(harness.tick().method, 'heartbeat');
  }
  assert.equal(harness.calls.filter(call => call.method === 'update').length, 1);
});

for (const [inputField, value, outputFields] of [
  ['pid', 654, ['pid']],
  ['caption', 'Changed caption', ['title']],
  ['resourceClass', 'changed.application', ['appId', 'resourceClass']],
  ['resourceName', 'changed-instance', ['resourceName']],
  ['desktopFileName', 'changed.desktop', ['desktopFileName']],
  ['iconName', 'changed-icon', ['iconName']],
]) {
  verify(`actual ${inputField} change publishes ${outputFields.join(' and ')}`, () => {
    const harness = createHarness();
    harness.succeed();
    harness.state.windows[0][inputField] = value;
    const changed = harness.tick();
    assert.equal(changed.method, 'update');
    for (const outputField of outputFields) {
      assert.equal(changed.payload[0][outputField], value);
    }
    harness.succeed();
    assert.equal(harness.tick().method, 'heartbeat');
  });
}

for (const field of ['pid', 'title', 'appId', 'resourceClass', 'resourceName', 'desktopFileName', 'iconName']) {
  verify(`comparison independently checks ${field}`, () => {
    const harness = createHarness();
    harness.succeed();
    const accepted = structuredClone(harness.state.receiverWindows);
    const previous = harness.context.lastPublishedWindows[0][field];
    harness.context.lastPublishedWindows[0][field] = typeof previous === 'number' ? previous + 1 : previous + '-older';
    const repaired = harness.tick();
    assert.equal(repaired.method, 'update');
    assert.deepEqual(repaired.payload, accepted);
    harness.succeed();
    assert.equal(harness.tick().method, 'heartbeat');
  });
}

verify('a rejected initial update is retried until an acknowledged update exists', () => {
  const harness = createHarness();
  const failed = harness.calls[0];
  const retry = harness.tick();
  assert.equal(retry.method, 'update');
  assert.deepEqual(retry.payload, failed.payload);
  assert.equal(harness.context.lastPublishedWindows, null);
  harness.succeed(retry);
  assert.equal(harness.tick().method, 'heartbeat');
});

verify('a rejected changed update does not replace the accepted cache and is retried', () => {
  const harness = createHarness();
  harness.succeed();
  const accepted = structuredClone(harness.state.receiverWindows);
  harness.state.windows[0].caption = 'Failed change';
  const failed = harness.tick();
  assert.equal(failed.method, 'update');
  const retry = harness.tick();
  assert.equal(retry.method, 'update');
  assert.deepEqual(retry.payload, failed.payload);
  assert.deepEqual(harness.state.receiverWindows, accepted);
  harness.state.windows = [baseline()];
  const restored = harness.tick();
  assert.equal(restored.method, 'update');
  assert.deepEqual(restored.payload, accepted);
  harness.succeed(restored);
  assert.equal(harness.tick().method, 'heartbeat');
  harness.state.windows[0].caption = 'Failed change';
  const acceptedRetry = harness.tick();
  harness.succeed(acceptedRetry);
  assert.equal(harness.tick().method, 'heartbeat');
});

verify('an applied update with a lost acknowledgement is resynchronized when windows return to an older value', () => {
  const harness = createHarness();
  harness.succeed();
  const original = structuredClone(harness.state.receiverWindows);
  harness.state.windows[0].caption = 'Applied without acknowledgement';
  const unacknowledged = harness.tick();
  assert.equal(unacknowledged.method, 'update');
  harness.accept(unacknowledged);
  assert.equal(harness.state.receiverWindows[0].title, 'Applied without acknowledgement');
  harness.state.windows = [baseline()];
  const restored = harness.tick();
  assert.equal(restored.method, 'update', 'an unconfirmed newer update requires complete resynchronization');
  assert.deepEqual(restored.payload, original);
  harness.succeed(restored);
  assert.deepEqual(harness.state.receiverWindows, original);
  assert.equal(harness.tick().method, 'heartbeat');
  harness.acknowledge(unacknowledged);
  assert.equal(harness.context.lastPublishedWindows[0].title, 'First window');
  assert.equal(harness.tick().method, 'heartbeat');
});

verify('out-of-order successful callbacks preserve the newest accepted cache and resend restored data', () => {
  const harness = createHarness();
  harness.succeed();
  harness.state.windows[0].caption = 'Older in-flight update';
  const older = harness.tick();
  harness.accept(older);
  harness.state.windows[0].caption = 'Newest in-flight update';
  const newer = harness.tick();
  harness.accept(newer);
  harness.acknowledge(newer);
  harness.acknowledge(older);
  assert.equal(harness.context.lastPublishedWindows[0].title, 'Newest in-flight update');
  assert.equal(harness.state.receiverWindows[0].title, 'Newest in-flight update');
  harness.state.windows[0].caption = 'Older in-flight update';
  const restored = harness.tick();
  assert.equal(restored.method, 'update', 'restoring an earlier value must not heartbeat over stale receiver data');
  assert.equal(restored.payload[0].title, 'Older in-flight update');
  harness.succeed(restored);
  assert.equal(harness.tick().method, 'heartbeat');
  assert.equal(harness.state.receiverWindows[0].title, 'Older in-flight update');
});

verify('window removal, empty initial lists, and taskbar exclusions retain publication semantics', () => {
  const harness = createHarness([null, { ...baseline(), pid: 0 }, { ...baseline(), skipTaskbar: true }]);
  assert.deepEqual(harness.calls[0].payload, []);
  harness.succeed();
  assert.equal(harness.tick().method, 'heartbeat');
  harness.state.windows = [baseline()];
  const added = harness.tick();
  assert.equal(added.method, 'update');
  assert.equal(added.payload.length, 1);
  harness.succeed();
  harness.state.windows = [];
  const removed = harness.tick();
  assert.equal(removed.method, 'update');
  assert.deepEqual(removed.payload, []);
  harness.succeed();
  assert.equal(harness.tick().method, 'heartbeat');
});

verify('successful replies avoid owner queries during normal operation', () => {
  const harness = createHarness();
  harness.succeed();
  for (let heartbeatIndex = 0; heartbeatIndex < 12; heartbeatIndex += 1) {
    harness.state.now += 2000;
    const heartbeat = harness.tick();
    assert.equal(heartbeat.method, 'heartbeat');
    harness.acknowledge(heartbeat);
  }
  assert.equal(harness.calls.filter(call => call.method === 'NameHasOwner').length, 0);
  assert.equal(harness.calls.filter(call => call.method === 'unloadScript').length, 0);
});

verify('a disappeared receiver owner stops the timer and unloads the exact script name', () => {
  const harness = createHarness();
  harness.succeed();
  harness.state.now += 6999;
  assert.equal(harness.tick().method, 'heartbeat');
  assert.equal(harness.calls.filter(call => call.method === 'NameHasOwner').length, 0);
  harness.state.now += 1;
  assert.equal(harness.tick().method, 'heartbeat');
  const ownerCheck = harness.calls.find(call => call.method === 'NameHasOwner');
  assert(ownerCheck);
  ownerCheck.callback(false);
  assert.equal(harness.calls.at(-1).method, 'unloadScript');
  assert.equal(harness.timers[0].started, false);
  assert.equal(harness.context.stopping, true);
  const stoppedCount = harness.calls.length;
  vm.runInContext('publishWindows()', harness.context, { timeout: 1000 });
  ownerCheck.callback(false);
  assert.equal(harness.calls.length, stoppedCount, 'late checks cannot publish or unload twice');
});

verify('an existing but busy receiver owner is not unloaded and ownership checks are rate limited', () => {
  const harness = createHarness();
  harness.succeed();
  harness.state.now += 7000;
  harness.tick();
  const ownerCheck = harness.calls.find(call => call.method === 'NameHasOwner');
  ownerCheck.callback(true);
  assert.equal(harness.timers[0].started, true);
  assert.equal(harness.calls.filter(call => call.method === 'unloadScript').length, 0);
  harness.state.now += 6999;
  harness.tick();
  assert.equal(harness.calls.filter(call => call.method === 'NameHasOwner').length, 1);
  harness.state.now += 1;
  harness.tick();
  assert.equal(harness.calls.filter(call => call.method === 'NameHasOwner').length, 2);
  assert.equal(harness.calls.filter(call => call.method === 'unloadScript').length, 0);
});

verify('a failed owner query can be retried after the rate limit expires', () => {
  const harness = createHarness();
  harness.state.now += 7000;
  assert.equal(harness.tick().method, 'update');
  assert.equal(harness.calls.filter(call => call.method === 'NameHasOwner').length, 1);
  harness.state.now += 6999;
  harness.tick();
  assert.equal(harness.calls.filter(call => call.method === 'NameHasOwner').length, 1);
  harness.state.now += 1;
  harness.tick();
  const ownerChecks = harness.calls.filter(call => call.method === 'NameHasOwner');
  assert.equal(ownerChecks.length, 2);
  ownerChecks[1].callback(false);
  assert.equal(harness.timers[0].started, false);
  assert.equal(harness.calls.at(-1).method, 'unloadScript');
});

verify('a late false owner reply cannot unload a receiver that acknowledged a newer publication', () => {
  const harness = createHarness();
  harness.succeed();
  harness.state.now += 7000;
  const heartbeat = harness.tick();
  const ownerCheck = harness.calls.find(call => call.method === 'NameHasOwner');
  harness.acknowledge(heartbeat);
  harness.state.now += 8000;
  ownerCheck.callback(false);
  assert.equal(harness.calls.filter(call => call.method === 'unloadScript').length, 0);
  assert.equal(harness.timers[0].started, true);
  assert.equal(harness.context.stopping, false);
  harness.state.windows[0].caption = 'Recovered receiver';
  const recovered = harness.tick();
  assert.equal(recovered.method, 'update');
  harness.succeed(recovered);
  harness.state.now += 2000;
  assert.equal(harness.tick().method, 'heartbeat');
});

verify('clock rollback resets reply and query windows without preventing later orphan collection', () => {
  const harness = createHarness();
  harness.succeed();
  harness.state.now += 7000;
  harness.tick();
  const staleCheck = harness.calls.find(call => call.method === 'NameHasOwner');
  harness.state.now = 50000;
  harness.tick();
  assert.equal(harness.context.lastReplyAt, 50000);
  assert.equal(harness.context.lastOwnerCheckAt, 50000);
  staleCheck.callback(false);
  assert.equal(harness.calls.filter(call => call.method === 'unloadScript').length, 0);
  harness.state.now += 6999;
  harness.tick();
  assert.equal(harness.calls.filter(call => call.method === 'NameHasOwner').length, 1);
  harness.state.now += 1;
  harness.tick();
  const ownerChecks = harness.calls.filter(call => call.method === 'NameHasOwner');
  assert.equal(ownerChecks.length, 2);
  ownerChecks[1].callback(false);
  assert.equal(harness.calls.at(-1).method, 'unloadScript');
  assert.equal(harness.timers[0].started, false);
});

console.log(`Verified ${scenarios} script scenarios from ${sourcePath}`);
