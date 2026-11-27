#pragma once
#include <pc_core_export.h>
#include <QByteArray>
#include <QObject>
#include <QString>
#include <vector>

namespace pc::core {

// Bericht des Projekts (z. B. PDF zu einer Registrierung). Der Inhalt wird mit dem Projekt gespeichert.
struct Report {
    QString id;               // "B0001"
    QString name;             // Anzeigename im Projektbrowser
    QString kind;             // "registration"
    QString created;          // ISO-8601, UTC
    QByteArray pdf;           // fertiges PDF
};

class PC_CORE_EXPORT ReportManager : public QObject {
    Q_OBJECT
public:
    explicit ReportManager(QObject* parent = nullptr) : QObject(parent) {}

    const std::vector<Report>& reports() const { return m_reports; }
    const Report* find(const QString& id) const;
    int counter() const { return m_counter; }

    // Neuer Bericht; gibt die Id zurueck. created leer = jetzt.
    QString add(const QString& name, const QString& kind, const QByteArray& pdf, const QString& created = {});
    bool rename(const QString& id, const QString& name);
    bool remove(const QString& id);
    void clear();
    // Projekt laden
    void restore(std::vector<Report> reports, int counter);

signals:
    void changed();

private:
    std::vector<Report> m_reports;
    int m_counter = 0;
};

}  // namespace pc::core
