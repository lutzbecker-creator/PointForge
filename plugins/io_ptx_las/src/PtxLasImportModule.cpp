#include "PtxLasImportModule.h"
#include "PtxLasReader.h"
#include <pc/core/ExtensionRegistry.h>
#include <pc/core/IImportProvider.h>
#include <QFileInfo>
#include <filesystem>

using namespace pc;

namespace {

class PtxLasProvider : public core::IImportProvider {
public:
    QString formatName() const override { return QStringLiteral("PTX und LAS (Leica, FARO)"); }
    QStringList extensions() const override
    {
        return {QStringLiteral("ptx"), QStringLiteral("las"), QStringLiteral("laz")};
    }

    core::ImportOutcome read(const QString& path, uint32_t firstStationIdx,
                             core::ProgressSink& progress) const override
    {
        ioptxlas::ReadOptions opt;
        opt.firstStationIdx = firstStationIdx;
        opt.progress = &progress;
        ioptxlas::ReadResult r = ioptxlas::readFile(std::filesystem::path(path.toStdWString()), opt);

        core::ImportOutcome out;
        out.format = QString::fromStdString(r.format);
        out.description = QString::fromStdString(r.description);
        out.cancelled = r.cancelled;
        if (!r.error.empty())
            out.error = QString::fromStdString(r.error);
        if (!r.ok())
            return out;
        const QString base = QFileInfo(path).completeBaseName();
        int index = 0;
        for (ioptxlas::ScanData& s : r.scans) {
            ++index;
            core::ImportedScan scan;
            scan.name = r.scans.size() == 1 ? base : QStringLiteral("%1 – Scan %2").arg(base).arg(index);
            scan.pointCount = s.pointCount;
            scan.chunks = std::move(s.chunks);
            scan.hasPose = s.hasPose;
            if (s.hasPose)
                for (int i = 0; i < 16; ++i)
                    scan.pose.data()[i] = s.pose[static_cast<size_t>(i)];
            if (s.hasPosition) {
                scan.hasPosition = true;
                scan.position = base::Vec3d(s.position[0], s.position[1], s.position[2]);
            }
            out.skipped += s.skipped;
            out.scans.push_back(std::move(scan));
        }
        return out;
    }
};

}  // namespace

void PtxLasImportModule::registerExtensions(core::ExtensionRegistry& ext)
{
    ext.add<core::IImportProvider>(std::make_shared<PtxLasProvider>());
}
