#pragma once
#include <memory>
#include <typeindex>
#include <unordered_map>
#include <vector>

namespace pc::core {

// Typisierte Sammelstelle fuer Erweiterungen (Importer, Algorithmen, Werkzeuge).
// Ein Plugin ruft z. B. ext.add<IImportProvider>(std::make_shared<E57Importer>()) auf,
// ein anderes Modul liest mit ext.all<IImportProvider>().
class ExtensionRegistry {
public:
    template <class T>
    void add(std::shared_ptr<T> extension)
    {
        m_items.emplace(std::type_index(typeid(T)), std::static_pointer_cast<void>(extension));
    }

    template <class T>
    std::vector<std::shared_ptr<T>> all() const
    {
        std::vector<std::shared_ptr<T>> result;
        auto range = m_items.equal_range(std::type_index(typeid(T)));
        for (auto it = range.first; it != range.second; ++it)
            result.push_back(std::static_pointer_cast<T>(it->second));
        return result;
    }

private:
    std::unordered_multimap<std::type_index, std::shared_ptr<void>> m_items;
};

}  // namespace pc::core
