#include <pc/core/DataManager.h>
#include <pc/core/UndoStack.h>
#include <algorithm>

namespace pc::core {

void DataManager::restore(std::vector<PointCloudDataset> datasets, int counter)
{
    m_datasets = std::move(datasets);
    m_counter = counter;
    emit datasetsReset();
}

void DataManager::clear()
{
    restore({}, 0);
}

QString DataManager::nextId() const
{
    return QString("D%1").arg(m_counter + 1, 4, 10, QChar('0'));
}

QString DataManager::addDataset(PointCloudDataset ds)
{
    ds.datasetId = QString("D%1").arg(++m_counter, 4, 10, QChar('0'));
    const QString id = ds.datasetId;
    m_datasets.push_back(std::move(ds));
    emit datasetAdded(id);
    return id;
}

bool DataManager::removeDataset(const QString& id)
{
    auto it = std::remove_if(m_datasets.begin(), m_datasets.end(),
                             [&](const PointCloudDataset& d) { return d.datasetId == id; });
    if (it == m_datasets.end())
        return false;
    m_datasets.erase(it, m_datasets.end());
    emit datasetRemoved(id);
    return true;
}

bool DataManager::setDisplayName(const QString& id, const QString& name)
{
    for (auto& d : m_datasets) {
        if (d.datasetId != id)
            continue;
        if (d.displayName != name) {
            d.displayName = name;
            emit datasetRenamed(id);
        }
        return true;
    }
    return false;
}

bool DataManager::setVisible(const QString& id, bool visible)
{
    UndoStack::Scope undo(m_undo, QStringLiteral("visibility"), QStringLiteral("Sichtbarkeit ändern"), QStringLiteral("visibility"));
    for (auto& d : m_datasets) {
        if (d.datasetId != id)
            continue;
        if (d.visible != visible) {
            d.visible = visible;
            emit datasetVisibilityChanged(id);
        }
        return true;
    }
    return false;
}

bool DataManager::setResident(const QString& id, std::vector<std::shared_ptr<PointCloudChunk>> chunks)
{
    for (auto& d : m_datasets) {
        if (d.datasetId != id)
            continue;
        if (!d.octree)
            return false;                 // ohne Octree gibt es nichts, wohin zurueckgeschaltet werden koennte
        d.resident = !chunks.empty();
        d.chunks = std::move(chunks);
        emit datasetResidencyChanged(id);
        return true;
    }
    return false;
}

bool DataManager::replacePoints(const QString& id, std::vector<std::shared_ptr<PointCloudChunk>> chunks,
                                std::shared_ptr<OctreeFile> octree, qint64 pointCount)
{
    for (auto& d : m_datasets) {
        if (d.datasetId != id)
            continue;
        if (d.octree)
            d.octree->discardClasses();         // die alte Zusatzdatei gehoert zu den alten Punkten
        d.octree = std::move(octree);
        d.chunks = std::move(chunks);
        d.resident = false;
        d.pointCount = pointCount;
        emit datasetResidencyChanged(id);
        emit datasetClassesChanged(id);
        return true;
    }
    return false;
}

bool DataManager::setOctree(const QString& id, std::shared_ptr<OctreeFile> octree)
{
    for (auto& d : m_datasets) {
        if (d.datasetId != id)
            continue;
        d.octree = std::move(octree);
        d.chunks.clear();
        d.chunks.shrink_to_fit();
        d.resident = false;
        emit datasetResidencyChanged(id);
        return true;
    }
    return false;
}

const PointCloudDataset* DataManager::dataset(const QString& id) const
{
    for (const auto& d : m_datasets)
        if (d.datasetId == id)
            return &d;
    return nullptr;
}

}  // namespace pc::core
