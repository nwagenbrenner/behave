#include "window.h"
int main(int argc, char** argv)
{
    QApplication app(argc, argv);
    GDALAllRegister();
    Window window(app.arguments().value(1));
    window.show();
    return app.exec();
}
