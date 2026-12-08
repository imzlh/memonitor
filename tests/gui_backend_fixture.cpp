#include <QByteArray>
#include <QtGlobal>

extern "C" Q_DECL_EXPORT void memonitor_set_software_scene_graph_v1()
{
    qputenv("MEMONITOR_BACKEND_TEST_PREPARED", QByteArrayLiteral("1"));
}
