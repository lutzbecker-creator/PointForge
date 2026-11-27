#pragma once
#include <pc_core_export.h>
#include <pc/base/Types.h>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QVector>
#include <map>
#include <memory>
#include <vector>

namespace pc::core {

class TransformationManager;

// Beschreibung eines Parameters einer Transformationsart (fuer das Auswahlfenster).
struct TransformParam {
    QString name;          // z. B. "tx", "κ"
    QString title;         // z. B. "Verschiebung X"
    QString unit;          // "m" oder (bei Winkeln) leer; Winkel werden intern im Bogenmass gehalten
    bool    isAngle = false;
    double  defaultValue = 0.0;
    QString key;           // ASCII-Name fuer die Befehlszeile: "tx", "omega", "kappa"
};

// Eine Transformationsart: wandelt Parameter in eine 4x4-Matrix (Welt -> Welt) und zurueck. Weitere Arten
// (Helmert mit Massstab, Best-Fit-Ergebnisse, ...) werden ueber RegistrationManager::registerModel ergaenzt.
class PC_CORE_EXPORT ITransformModel {
public:
    virtual ~ITransformModel() = default;
    virtual QString id() const = 0;               // stabil, wird im Projekt gespeichert
    virtual QString name() const = 0;             // Anzeigename
    virtual QString description() const = 0;
    virtual std::vector<TransformParam> params() const = 0;
    virtual base::Matrix4d matrix(const std::vector<double>& p) const = 0;
    // false, wenn die Matrix mit dieser Art nicht darstellbar ist (z. B. Kippung bei 4 Parametern).
    virtual bool fromMatrix(const base::Matrix4d& m, std::vector<double>& p) const = 0;
};

struct TransformSpec {
    QString modelId;
    std::vector<double> params;
    bool operator==(const TransformSpec&) const = default;
};

// Registrierung eines Scans: ein Korrekturschritt (Parameter einer Transformationsart) auf der Lage, die der Scan beim
// Import hatte (base). Wirksame Lage = Gruppe * Korrektur * base.
struct ScanRegistration {
    QString scanId;
    base::Matrix4d base = base::Matrix4d::Identity();
    TransformSpec own;
    QString groupId;                 // leer = keiner Gruppe zugeordnet
    // true (Standard): der Scan bleibt horizontal; Neigung (Drehung um X und Y) wird weder mit dem Gizmo noch im
    // Transformationsfenster geaendert. Scans ohne Eintrag gelten ebenfalls als horizontal.
    bool keepHorizontal = true;
    // true: der Scan ist festgehalten (Referenz): seine Lage laesst sich nicht aendern, bis die Festhaltung aufgehoben wird.
    bool fixed = false;
    bool operator==(const ScanRegistration&) const = default;
};

struct RegistrationGroup {
    QString id;                      // "R0001"
    QString name;
    TransformSpec transform;         // wirkt auf alle Mitglieder (in Projektkoordinaten)
    bool fixed = false;              // ganze Gruppe festgehalten: alle Mitglieder gelten als festgehalten
    bool operator==(const RegistrationGroup&) const = default;
};

class PC_CORE_EXPORT RegistrationManager : public QObject {
    Q_OBJECT
public:
    explicit RegistrationManager(TransformationManager& transforms, QObject* parent = nullptr);
    ~RegistrationManager() override;

    // ---- Transformationsarten
    void registerModel(std::unique_ptr<ITransformModel> m);
    const std::vector<std::unique_ptr<ITransformModel>>& models() const { return m_models; }
    const ITransformModel* model(const QString& id) const;
    static QString defaultModelId() { return QStringLiteral("rigid6"); }
    TransformSpec identitySpec(const QString& modelId) const;
    base::Matrix4d matrixOf(const TransformSpec& s) const;       // Einheitsmatrix bei unbekannter Art

    // ---- Scans
    const ScanRegistration* registration(const QString& scanId) const;
    // Setzt die Korrektur eines Scans (legt den Eintrag an, merkt dabei die bisherige Lage als base) und wendet an.
    // false (nichts geaendert), wenn der Scan festgehalten ist.
    bool setScanTransform(const QString& scanId, const TransformSpec& spec);
    // Zurueck auf die Lage beim Import (Parameter null), Gruppenzugehoerigkeit bleibt.
    bool resetScan(const QString& scanId);          // false bei festgehaltenem Scan
    // Horizontal beibehalten (siehe ScanRegistration::keepHorizontal). Scans ohne Eintrag: true.
    bool keepsHorizontal(const QString& scanId) const;
    void setKeepHorizontal(const QStringList& scanIds, bool keep);
    // Bewegt die Scans um d (Welt -> Welt, Projektkoordinaten), z. B. aus dem Gizmo: Verschiebung und/oder Drehung um einen
    // Punkt. Gruppen werden beruecksichtigt (die Korrektur des Scans wird so geaendert, dass die wirksame Lage um d wandert).
    // Scans mit "Horizontale beibehalten" nehmen keine Neigung an; sie werden nicht bewegt und im Ergebnis genannt.
    QStringList applyWorldDelta(const QStringList& scanIds, const base::Matrix4d& d);
    // Festhalten (Referenz): festgehaltene Scans und Gruppen bleiben bei Gizmo, Transformationsfenster und Befehlen an Ort
    // und Stelle. So lassen sich Teilbereiche einzeln registrieren und weitere Scans an sie anhaengen.
    bool isFixed(const QString& scanId) const;         // Scan selbst oder seine Gruppe festgehalten
    bool isScanFixed(const QString& scanId) const;     // nur der Scan selbst
    bool isGroupFixed(const QString& groupId) const;
    // Beim Laden eines Projekts: haelt Scans fest, auch wenn sie noch keine Registrierung haben (dann entsteht eine
    // leere aus der Importlage). Ohne Rueckgaengig-Schritt.
    void restoreFixed(const QStringList& scanIds);
    void setFixed(const QStringList& scanIds, bool fixed);
    void setGroupFixed(const QString& groupId, bool fixed);
    QStringList fixedScans() const;                    // Scans mit eigener Festhaltung (ohne die ueber Gruppen)
    // Wirksame Lage und Standpunktkoordinaten (Ursprung des Scans in Projektkoordinaten).
    base::Matrix4d effective(const QString& scanId) const;
    base::Vec3d origin(const QString& scanId) const;

    // ---- Gruppen
    const std::vector<RegistrationGroup>& groups() const { return m_groups; }
    const RegistrationGroup* group(const QString& id) const;
    QString groupOf(const QString& scanId) const;
    QStringList members(const QString& groupId) const;
    QString createGroup(const QString& name, const QStringList& scanIds);
    bool renameGroup(const QString& id, const QString& name);
    // Nimmt Scans auf (aus einer anderen Gruppe heraus). Die Scans bleiben dabei an ihrer Stelle im Raum.
    void addToGroup(const QString& groupId, const QStringList& scanIds);
    // Entfernt Scans aus ihrer Gruppe; sie behalten ihre aktuelle Lage.
    void removeFromGroup(const QStringList& scanIds);
    // Aufloesen: Mitglieder behalten ihre aktuelle Lage.
    bool removeGroup(const QString& id);
    // false, wenn die Gruppe oder eines ihrer Mitglieder festgehalten ist.
    bool setGroupTransform(const QString& groupId, const TransformSpec& spec);
    // Uebergibt die Gruppentransformation an die Mitglieder (Korrektur der Mitglieder += Gruppe); die Gruppe wird danach
    // wieder neutral. Die Lage aller Scans bleibt gleich. Mitglieder, deren Art die Lage nicht darstellen kann, wechseln
    // auf "rigid6".
    void bakeGroup(const QString& groupId);

    // ---- Rueckgaengig: Schnappschuss aller Registrierungen und Gruppen (ohne Zaehler, damit IDs nicht doppelt vergeben werden)
    struct Snapshot {
        std::vector<ScanRegistration> scans;
        std::vector<RegistrationGroup> groups;
        bool operator==(const Snapshot&) const = default;
    };
    Snapshot snapshot() const;
    void restoreSnapshot(const Snapshot& s);       // wendet die Lagen an und meldet applied() und changed()
    void setUndoStack(class UndoStack* u) { m_undo = u; }

    // ---- Projekt speichern/laden (die Matrizen der TransformationManager werden mit dem Projekt gespeichert)
    std::vector<ScanRegistration> allScans() const;
    int groupCounter() const { return m_groupCounter; }
    void restore(std::vector<ScanRegistration> scans, std::vector<RegistrationGroup> groups, int groupCounter);
    void clear();
    void forgetScan(const QString& scanId);

signals:
    void changed();          // Eintraege oder Gruppen geaendert (Projektbrowser, Dialoge)
    void applied();          // Lagen im Raum geaendert (Ansicht neu aufbauen, Projekt als geaendert markieren)
    // Vorschau waehrend des Ziehens (Gizmo, Schnittfenster): die Scans scanIds sind um die Weltbewegung d (4x4, zeilenweise, Welt' = d * Welt)
    // verschoben, ohne dass sich etwas geaendert hat. Fenster zeigen das als Vorschau; sie endet mit der Neuberechnung nach applied() oder previewCleared().
    void previewDelta(const QStringList& scanIds, const QVector<double>& d16);
    void previewCleared();

private:
    ScanRegistration& ensure(const QString& scanId);
    void apply(const QStringList& scanIds);
    void setOwnMatrix(ScanRegistration& r, const base::Matrix4d& m);

    class UndoStack* m_undo = nullptr;
    TransformationManager& m_transforms;
    std::vector<std::unique_ptr<ITransformModel>> m_models;
    std::map<QString, ScanRegistration> m_scans;
    std::vector<RegistrationGroup> m_groups;
    int m_groupCounter = 0;
};

}  // namespace pc::core
