#pragma once
#include "landscape.h"
#include <QApplication>
#include <QBuffer>
#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QFutureWatcher>
#include <QInputDialog>
#include <QLabel>
#include <QPushButton>
#include <QProgressDialog>
#include <QScrollArea>
#include <QWebChannel>
#include <QWebEngineSettings>
#include <QWebEngineView>
#include <QtConcurrent>
#include <gdal_priv.h>
#include <optional>

inline QString coordinates(Bounds b)
{
    return QString("[%1,%2,%3,%4]")
        .arg(b.west, 0, 'g', 15)
        .arg(b.south, 0, 'g', 15)
        .arg(b.east, 0, 'g', 15)
        .arg(b.north, 0, 'g', 15);
}

class Bridge : public QObject
{
    Q_OBJECT
  public slots:
    void ready()
    {
        emit initialized();
    }
    void clear()
    {
        emit cleared();
    }
    void select(double w, double s, double e, double n)
    {
        emit selected(w, s, e, n);
    }
  signals:
    void initialized();
    void cleared();
    void selected(double, double, double, double);
};

// Keep the page's channel restricted to selection events.
class Window : public QWidget
{
    QWebEngineView* map = new QWebEngineView;
    QWidget* panel = new QWidget;
    QLabel* file = new QLabel("No landscape loaded");
    QLabel* status = new QLabel("Starting MapLibre…");
    QLabel* output = new QLabel;
    QLabel* ramp = new QLabel;
    QComboBox* mode = new QComboBox;
    QComboBox* layer = new QComboBox;
    QCheckBox* swap = new QCheckBox("TIFF band 7 is bulk density");
    QPushButton* run = new QPushButton("Run selection");
    QPushButton* save = new QPushButton("Export GeoTIFF…");
    QPushButton* download = new QPushButton("Download LANDFIRE…");
    FireWeather weather;
    QString path;
    std::optional<Bounds> selection;
    std::shared_ptr<Grid> grid;
    Bridge bridge;
    QWebChannel channel;
    bool busy = false;
    QProgressDialog* progress = nullptr;
    std::shared_ptr<std::atomic_bool> cancelled = std::make_shared<std::atomic_bool>(false);

    void js(QString code)
    {
        map->page()->runJavaScript(code);
    }
    void updateButtons()
    {
        run->setEnabled(selection && !path.isEmpty());
        download->setEnabled(selection && !selection->point());
        save->setEnabled(bool(grid));
        layer->setEnabled(grid && grid->results.size() > 1);
    }
    void reset()
    {
        grid.reset();
        output->clear();
        ramp->hide();
        js("remove('result')");
        updateButtons();
    }
    void load(QString name)
    {
        try
        {
            auto bounds = inspect(name);
            path = name;
            file->setText(QFileInfo(path).fileName());
            file->setToolTip(path);
            selection.reset();
            swap->setChecked(false);
            swap->setEnabled(!path.endsWith(".lcp", Qt::CaseInsensitive));
            reset();
            js("landscape(" + coordinates(bounds) + ")");
            status->setText("Select a point or area inside the green outline.");
        }
        catch (const std::exception& e)
        {
            status->setText(e.what());
        }
    }
    template <class Job, class Done> void background(QString message, Job job, Done done)
    {
        busy = true;
        panel->setEnabled(false);
        map->setEnabled(false);
        status->setText(message);
        auto watcher = new QFutureWatcher<QString>(this);
        connect(watcher, &QFutureWatcher<QString>::finished, this, [this, watcher, done] {
            if (progress)
            {
                progress->hide();
                progress->deleteLater();
                progress = nullptr;
            }
            busy = false;
            panel->setEnabled(true);
            map->setEnabled(true);
            auto error = watcher->result();
            watcher->deleteLater();
            if (error.isEmpty())
                done();
            else
                status->setText(error);
        });
        watcher->setFuture(QtConcurrent::run([job]() -> QString {
            try
            {
                job();
                return {};
            }
            catch (const std::exception& e)
            {
                return QString::fromUtf8(e.what());
            }
        }));
    }
    void display()
    {
        if (!grid)
            return;
        if (selection->point())
        {
            QStringList lines;
            for (int i = 0; i < FireResult::Count; ++i)
            {
                float value = grid->results.front().values[i];
                lines << QString("%1  <b>%2</b>")
                             .arg(layers[i])
                             .arg(value == FireResult::missing() ? "—" : QString::number(value, 'f', 2));
            }
            output->setText(lines.join("<br>"));
            return;
        }
        int i = layer->currentIndex();
        try
        {
            float maximum;
            auto image = grid->preview(i, maximum);
            QByteArray bytes;
            QBuffer buffer(&bytes);
            buffer.open(QIODevice::WriteOnly);
            image.save(&buffer, "PNG");
            js("overlay(" + coordinates(grid->extent) + ",'data:image/png;base64," +
               QString::fromLatin1(bytes.toBase64()) + "')");
            ramp->setStyleSheet(
                i == FireResult::SurfaceDirection
                    ? "background:qlineargradient(x1:0,y1:0,x2:1,y2:0,stop:0 red,stop:.17 magenta,stop:.33 "
                      "blue,stop:.5 cyan,stop:.67 lime,stop:.83 yellow,stop:1 red)"
                    : "background:qlineargradient(x1:0,y1:0,x2:1,y2:0,stop:0 #274ef2,stop:.2 cyan,stop:.47 "
                      "lime,stop:.73 yellow,stop:1 red)");
            ramp->show();
            output->setText(QString("0 &nbsp; · &nbsp; %1 maximum<br>%2 × %3 cells · transparent = NoData")
                                .arg(maximum, 0, 'g', 5)
                                .arg(grid->width)
                                .arg(grid->height));
        }
        catch (const std::exception& e)
        {
            status->setText(e.what());
        }
    }
    void calculate()
    {
        if (!selection || path.isEmpty() || busy)
            return;
        reset();
        auto result = std::make_shared<Grid>();
        background(
            "Calculating independent cells…",
            [result, p = path, b = *selection, w = weather, s = swap->isChecked()] {
                *result = simulate(p, b, w, s);
            },
            [this, result] {
                grid = result;
                status->setText("Run complete · " + coordinates(*selection));
                updateButtons();
                display();
            });
    }
    QString destination(QString title)
    {
        auto name = QFileDialog::getSaveFileName(this, title, {}, "GeoTIFF (*.tif *.tiff)");
        if (name.isEmpty())
            return {};
        if (!name.endsWith(".tif", Qt::CaseInsensitive) && !name.endsWith(".tiff", Qt::CaseInsensitive))
        {
            name += ".tif";
            if (QFileInfo::exists(name))
            {
                status->setText("Choose an unused TIFF filename.");
                return {};
            }
        }
        if (QFileInfo(name) == QFileInfo(path))
        {
            status->setText("Choose a file other than the input.");
            return {};
        }
        return name;
    }

  public:
    ~Window() override
    {
        *cancelled = true;
    }
    Window(QString initial)
    {
        setWindowTitle("Behave | Landscape fire behavior");
        resize(1260, 850);
        auto layout = new QHBoxLayout(this);
        layout->setContentsMargins(0, 0, 0, 0);
        auto sidebar = new QScrollArea;
        sidebar->setWidgetResizable(true);
        sidebar->setFixedWidth(334);
        sidebar->setWidget(panel);
        layout->addWidget(sidebar);
        layout->addWidget(map, 1);
        auto form = new QFormLayout(panel);
        form->setContentsMargins(18, 16, 18, 16);
        form->setVerticalSpacing(8);
        form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
        panel->setStyleSheet("QPushButton{padding:6px} QComboBox,QDoubleSpinBox{padding:3px} "
                             "QLabel[section=true]{font-size:16px;font-weight:600;padding-top:6px}");
        run->setStyleSheet("background:#106959;color:white;font-weight:bold;border-radius:4px;padding:10px");
        auto heading = [&](QString title) {
            auto label = new QLabel(title);
            label->setProperty("section", true);
            form->addRow(label);
        };
        heading("Behave  /  Landscape");
        auto open = new QPushButton("Open landscape…");
        form->addRow(open);
        file->setWordWrap(true);
        file->setTextFormat(Qt::PlainText);
        form->addRow(file);
        form->addRow(swap);
        mode->addItems({"Point", "Rectangle"});
        form->addRow("Selection", mode);
        form->addRow(download);
        heading("Wind & moisture");
        auto field = [&](QString name, double& value, double max) {
            auto box = new QDoubleSpinBox;
            box->setRange(0, max);
            box->setValue(value);
            form->addRow(name, box);
            connect(box, &QDoubleSpinBox::valueChanged, this, [this, &value](double v) {
                value = v;
                reset();
                status->setText("Inputs changed. Run again.");
            });
        };
        field("20 ft wind (m/s)", weather.wind20ftMps, 100);
        field("From (° north)", weather.windFromDegrees, 360);
        field("1 h dead (%)", weather.dead1, 100);
        field("10 h dead (%)", weather.dead10, 100);
        field("100 h dead (%)", weather.dead100, 100);
        field("Live herb (%)", weather.herb, 400);
        field("Live woody (%)", weather.woody, 400);
        field("Foliar (%)", weather.foliar, 400);
        form->addRow(run);
        status->setWordWrap(true);
        status->setTextFormat(Qt::PlainText);
        form->addRow(status);
        heading("Results");
        for (auto label : layers)
            layer->addItem(label);
        layer->setCurrentIndex(FireResult::FinalRate);
        form->addRow(layer);
        ramp->setFixedHeight(10);
        ramp->hide();
        form->addRow(ramp);
        output->setWordWrap(true);
        form->addRow(output);
        form->addRow(save);
        auto note = new QLabel("Final includes crown fire where applicable. Spotting assumes flat terrain "
                               "and local canopy height.");
        note->setWordWrap(true);
        form->addRow(note);
        panel->setEnabled(false);
        updateButtons();
        connect(open, &QPushButton::clicked, this, [this] {
            auto name = QFileDialog::getOpenFileName(this, "Open landscape", {},
                                                     "Landscape (*.lcp *.tif *.tiff *.LCP *.TIF *.TIFF)");
            if (!name.isEmpty())
                load(name);
        });
        connect(download, &QPushButton::clicked, this, [this] {
            auto b = *selection;
            if (b.east - b.west < .001 || b.north - b.south < .001)
            {
                status->setText("Select at least 0.001° in each direction.");
                return;
            }
            auto email =
                QInputDialog::getText(this, "LANDFIRE", "Email to send with the selected extent to USGS")
                    .trimmed();
            if (!email.contains('@'))
                return;
            auto name = destination("Save LANDFIRE landscape");
            if (name.isEmpty())
                return;
            *cancelled = false;
            progress = new QProgressDialog("Requesting landscape from LANDFIRE…", "Cancel", 0, 0, this);
            connect(progress, &QProgressDialog::canceled, this, [this] { *cancelled = true; });
            progress->show();
            background(
                "Waiting for LANDFIRE…",
                [b, email, name, flag = cancelled] { downloadLandscape(b, email, name, *flag); },
                [this, name] { load(name); });
        });
        connect(save, &QPushButton::clicked, this, [this] {
            auto name = destination("Export all eight result bands");
            if (!name.isEmpty())
                background(
                    "Writing GeoTIFF…", [g = grid, name] { g->save(name); },
                    [this, name] { status->setText("Saved " + name); });
        });
        connect(mode, &QComboBox::currentIndexChanged, this, [this](int index) {
            selection.reset();
            reset();
            js(index ? "mode(true)" : "mode(false)");
            status->setText(index ? "Select two corners to run or download." : "Select a point.");
        });
        connect(swap, &QCheckBox::toggled, this, [this] {
            reset();
            status->setText("Band order changed. Run again.");
        });
        connect(layer, &QComboBox::currentIndexChanged, this, [this] { display(); });
        connect(run, &QPushButton::clicked, this, &Window::calculate);
        connect(&bridge, &Bridge::cleared, this, [this] {
            if (!busy)
            {
                selection.reset();
                reset();
            }
        });
        connect(&bridge, &Bridge::selected, this, [this](double w, double s, double e, double n) {
            if (busy)
                return;
            selection = Bounds{w, s, e, n};
            reset();
            status->setText(path.isEmpty() ? "Open a landscape or select a rectangle for LANDFIRE."
                                           : coordinates(*selection));
            if (selection->point())
                calculate();
        });
        connect(&bridge, &Bridge::initialized, this, [this, initial] {
            panel->setEnabled(true);
            status->setText("Open a landscape or select a rectangle for LANDFIRE.");
            if (!initial.isEmpty())
                load(initial);
        });
        channel.registerObject("bridge", &bridge);
        map->page()->setWebChannel(&channel);
        map->settings()->setAttribute(QWebEngineSettings::LocalContentCanAccessRemoteUrls, true);
        map->load(QUrl("qrc:/map.html"));
    }
};
