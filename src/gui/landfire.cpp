#include "landscape.h"
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QEventLoop>
#include <QJsonDocument>
#include <QJsonObject>
#include <QUrlQuery>
#include <QTemporaryDir>
#include <QSaveFile>
#include <QThread>
#include <QTimer>
#include <cpl_vsi.h>
#include <cpl_string.h>
#include <stdexcept>
#include <algorithm>
#include <memory>

namespace
{
QByteArray fetch(QNetworkAccessManager& manager, const QUrl& url, const std::atomic_bool& cancel)
{
    if (url.scheme() != "https")
        throw std::runtime_error("Expected HTTPS download.");
    QNetworkRequest request(url);
    request.setTransferTimeout(90000);
    std::unique_ptr<QNetworkReply> reply(manager.get(request));
    QEventLoop wait;
    QObject::connect(reply.get(), &QNetworkReply::finished, &wait, &QEventLoop::quit);
    QTimer timer;
    QObject::connect(&timer, &QTimer::timeout, &wait, [&] {
        if (cancel)
            reply->abort();
    });
    timer.start(200);
    if (!reply->isFinished())
        wait.exec();
    if (cancel)
        throw std::runtime_error("Download cancelled.");
    if (reply->error() != QNetworkReply::NoError)
        throw std::runtime_error(reply->errorString().toStdString());
    return reply->readAll();
}

QJsonObject job(QNetworkAccessManager& manager, QString action, QUrlQuery query,
                const std::atomic_bool& cancel)
{
    QUrl url("https://lfps.usgs.gov/api/job/" + action);
    url.setQuery(query);
    auto obj = QJsonDocument::fromJson(fetch(manager, url, cancel)).object();
    if (obj.isEmpty())
        throw std::runtime_error("LANDFIRE returned an invalid job response.");
    return obj;
}
} // namespace

void downloadLandscape(Bounds b, QString email, QString destination, const std::atomic_bool& cancel)
{
    QNetworkAccessManager manager;
    QUrlQuery query;
    query.addQueryItem("Email", email.replace("+", "%2B"));
    int zone = std::clamp(1 + int((180 + (b.west + b.east) / 2) / 6), 1, 60);
    query.addQueryItem("Output_Projection", QString::number(32600 + zone));
    // Request standard LCP order, with CBH before CBD.
    query.addQueryItem(
        "Layer_List",
        "LF2020_Elev;LF2020_SlpD;LF2020_Asp;LF2024_FBFM40;LF2024_CC;LF2024_CH;LF2024_CBH;LF2024_CBD");
    QStringList coords;
    for (double d : {b.west, b.south, b.east, b.north})
        coords << QString::number(d, 'f', 7);
    query.addQueryItem("Area_of_Interest", coords.join(" "));
    auto submitted = job(manager, "submit", query, cancel);
    QString id;
    for (auto it = submitted.begin(); it != submitted.end(); ++it)
        if (it.key().compare("JobId", Qt::CaseInsensitive) == 0)
            id = it.value().toVariant().toString();
    if (id.isEmpty())
        throw std::runtime_error("LANDFIRE rejected the request. Check email, coverage and extent.");
    QUrlQuery poll;
    poll.addQueryItem("JobId", id);
    QString archive;
    for (int attempt = 0; attempt < 300 && archive.isEmpty(); ++attempt)
    {
        for (int i = 0; i < 30; ++i)
        {
            if (cancel)
                throw std::runtime_error("Download cancelled.");
            QThread::msleep(100);
        }
        auto response = job(manager, "status", poll, cancel);
        const auto status = response.value("status").toString();
        if (status == "Failed" || status == "Cancelled")
            throw std::runtime_error("LANDFIRE extraction failed.");
        if (status == "Succeeded")
            archive = response.value("outputFile").toString();
    }
    if (archive.isEmpty())
        throw std::runtime_error("LANDFIRE timed out.");
    QTemporaryDir tmp;
    if (!tmp.isValid())
        throw std::runtime_error("Cannot create temporary directory.");
    QFile zip(tmp.filePath("landscape.zip"));
    auto bytes = fetch(manager, QUrl(archive), cancel);
    if (!zip.open(QIODevice::WriteOnly) || zip.write(bytes) != bytes.size() || !zip.flush())
        throw std::runtime_error("Cannot store LANDFIRE archive.");
    zip.close();
    bytes.clear();
    QString root = "/vsizip/" + zip.fileName();
    CPLStringList files(VSIReadDirRecursive(root.toUtf8()), true);
    for (int i = 0; i < files.size(); ++i)
    {
        QString entry = QString::fromUtf8(files[i]);
        if (!entry.endsWith(".tif", Qt::CaseInsensitive))
            continue;
        auto path = root + "/" + entry;
        inspect(path);
        std::unique_ptr<VSILFILE, decltype(&VSIFCloseL)> input(VSIFOpenL(path.toUtf8(), "rb"), VSIFCloseL);
        QSaveFile out(destination);
        if (!input || !out.open(QIODevice::WriteOnly))
            throw std::runtime_error("Cannot extract landscape.");
        char buffer[65536];
        while (auto n = VSIFReadL(buffer, 1, sizeof(buffer), input.get()))
            if (out.write(buffer, n) != qint64(n))
                throw std::runtime_error("Landscape write failed.");
        if (!VSIFEofL(input.get()) || !out.commit())
            throw std::runtime_error("Incomplete landscape.");
        return;
    }
    throw std::runtime_error("No landscape TIFF in LANDFIRE archive.");
}
