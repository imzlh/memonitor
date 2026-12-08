#include <QQuickWindow>

extern "C" Q_DECL_EXPORT void memonitor_set_software_scene_graph_v1()
{
    QQuickWindow::setSceneGraphBackend(QStringLiteral("software"));
}
