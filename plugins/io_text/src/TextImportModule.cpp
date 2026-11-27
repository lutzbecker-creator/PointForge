#include "TextImportModule.h"
#include "TextImport.h"
#include <pc/core/ExtensionRegistry.h>
#include <pc/core/IImportProvider.h>
#include <QFileInfo>
#include <filesystem>

using namespace pc;

namespace {

class TextImportProvider : public core::IImportProvider {
public:
    QString formatName() const override { return QStringLiteral("ASCII und PLY"); }
    QStringList extensions() const override
    {
        return {QStringLiteral("xyz"), QStringLiteral("txt"), QStringLiteral("asc"), QStringLiteral("pts"),
                QStringLiteral("csv"), QStringLiteral("xyzrgb"), QStringLiteral("ply")};
    }

    core::ImportOutcome read(const QString& path, uint32_t firstStationIdx,
                             core::ProgressSink& progress) const override
    {
        iotext::ImportOptions opt;
        opt.stationIdx = firstStationIdx;
        opt.progress = &progress;
        iotext::ImportResult r = iotext::importFile(std::filesystem::path(path.toStdWString()), opt);

        core::ImportOutcome out;
        out.format = QString::fromStdString(r.format);
        out.description = QString::fromStdString(r.description);
        out.skipped = r.skippedLines;
        out.cancelled = r.cancelled;
        if (!r.error.empty())
            out.error = QString::fromStdString(r.error);
        if (r.ok()) {
            core::ImportedScan scan;
            scan.name = QFileInfo(path).completeBaseName();
            scan.pointCount = r.pointCount;
            scan.chunks = std::move(r.chunks);
            out.scans.push_back(std::move(scan));
        }
        return out;
    }
};

}  // namespace

void TextImportModule::registerExtensions(core::ExtensionRegistry& ext)
{
    ext.add<core::IImportProvider>(std::make_shared<TextImportProvider>());
}
