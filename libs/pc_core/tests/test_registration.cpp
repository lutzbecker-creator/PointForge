#include <QtTest>
#include <pc/core/RegistrationManager.h>
#include <pc/core/TransformationManager.h>
#include <pc/core/ApplicationContext.h>
#include <cmath>

using namespace pc::core;
using pc::base::Matrix4d;

namespace {
bool near(const Matrix4d& a, const Matrix4d& b, double tol = 1e-9)
{
    return (a - b).cwiseAbs().maxCoeff() < tol;
}
Matrix4d poseOf(double x, double y, double z, double kappa)
{
    Matrix4d m = Matrix4d::Identity();
    m(0, 0) = std::cos(kappa); m(0, 1) = -std::sin(kappa);
    m(1, 0) = std::sin(kappa); m(1, 1) = std::cos(kappa);
    m(0, 3) = x; m(1, 3) = y; m(2, 3) = z;
    return m;
}
}  // namespace

class TestRegistration : public QObject {
    Q_OBJECT
private slots:
    void modelsRoundTrip()
    {
        TransformationManager tm;
        RegistrationManager rm(tm);
        QVERIFY(rm.model("rigid6") && rm.model("four"));
        TransformSpec s{"rigid6", {1.5, -2.0, 0.25, 0.1, -0.2, 0.7}};
        const Matrix4d m = rm.matrixOf(s);
        std::vector<double> p;
        QVERIFY(rm.model("rigid6")->fromMatrix(m, p));
        QVERIFY(near(rm.model("rigid6")->matrix(p), m));
        // 4 Parameter: nur Drehung um Z darstellbar
        QVERIFY(!rm.model("four")->fromMatrix(m, p));
        QVERIFY(rm.model("four")->fromMatrix(poseOf(1, 2, 3, 0.4), p));
        QCOMPARE(int(p.size()), 4);
    }

    void scanRegistrationAppliesAndKeepsBase()
    {
        TransformationManager tm;
        RegistrationManager rm(tm);
        const Matrix4d base = poseOf(10, 20, 1, 0.3);
        tm.set("D1", base);
        QSignalSpy applied(&rm, &RegistrationManager::applied);
        rm.setScanTransform("D1", {"four", {1, 2, 3, 0.5}});
        QCOMPARE(applied.count(), 1);
        QVERIFY(near(tm.get("D1"), rm.matrixOf({"four", {1, 2, 3, 0.5}}) * base));
        rm.resetScan("D1");
        QVERIFY(near(tm.get("D1"), base));
    }

    void groupTransformMovesMembersAndBakeKeepsPosition()
    {
        TransformationManager tm;
        RegistrationManager rm(tm);
        tm.set("A", poseOf(0, 0, 0, 0));
        tm.set("B", poseOf(5, 0, 0, 0));
        const QString g = rm.createGroup("Block", {"A", "B"});
        QVERIFY(near(tm.get("B"), poseOf(5, 0, 0, 0)));            // Aufnahme aendert die Lage nicht
        rm.setGroupTransform(g, {"rigid6", {100, 0, 0, 0, 0, 0}});
        QVERIFY(near(tm.get("A"), poseOf(100, 0, 0, 0)));
        QVERIFY(near(tm.get("B"), poseOf(105, 0, 0, 0)));
        const Matrix4d beforeA = tm.get("A"), beforeB = tm.get("B");
        rm.bakeGroup(g);
        QVERIFY(near(tm.get("A"), beforeA) && near(tm.get("B"), beforeB));
        QVERIFY(near(rm.matrixOf(rm.group(g)->transform), Matrix4d::Identity()));
        QVERIFY(near(rm.matrixOf(rm.registration("B")->own) * rm.registration("B")->base, beforeB));
    }

    void addingToTransformedGroupDoesNotJump()
    {
        TransformationManager tm;
        RegistrationManager rm(tm);
        tm.set("A", poseOf(0, 0, 0, 0));
        tm.set("C", poseOf(7, 7, 0, 0.2));
        const QString g = rm.createGroup("G", {"A"});
        rm.setGroupTransform(g, {"four", {50, 0, 0, 0.3}});
        const Matrix4d cBefore = tm.get("C");
        rm.addToGroup(g, {"C"});
        QVERIFY(near(tm.get("C"), cBefore, 1e-8));
        rm.setGroupTransform(g, {"four", {60, 0, 0, 0.3}});         // C folgt jetzt der Gruppe
        QVERIFY(!near(tm.get("C"), cBefore, 1e-3));
    }

    void dissolvingKeepsPositions()
    {
        TransformationManager tm;
        RegistrationManager rm(tm);
        tm.set("A", poseOf(1, 1, 1, 0));
        const QString g = rm.createGroup("G", {"A"});
        rm.setGroupTransform(g, {"rigid6", {10, 0, 0, 0, 0, 0.5}});
        const Matrix4d before = tm.get("A");
        QVERIFY(rm.removeGroup(g));
        QVERIFY(near(tm.get("A"), before, 1e-8));
        QVERIFY(rm.groups().empty() && rm.groupOf("A").isEmpty());
    }

    void undoRedoRestoresRegistration()
    {
        ApplicationContext ctx;
        auto& tm = ctx.transforms();
        auto& rm = ctx.registration();
        tm.set("A", poseOf(1, 2, 3, 0.1));
        const Matrix4d base = tm.get("A");
        rm.setScanTransform("A", {"rigid6", {5, 0, 0, 0, 0, 0}});
        QVERIFY(ctx.undo().canUndo());
        QVERIFY(!near(tm.get("A"), base));
        QVERIFY(ctx.undo().undo());                     // Eintrag wieder entfernt: zurueck auf die Importlage
        QVERIFY(near(tm.get("A"), base));
        QVERIFY(rm.registration("A") == nullptr);
        QVERIFY(ctx.undo().redo());
        QVERIFY(!near(tm.get("A"), base));
        QVERIFY(rm.registration("A") != nullptr);
    }

    void quickEditsOfOneScanMergeIntoOneStep()
    {
        ApplicationContext ctx;
        ctx.transforms().set("A", poseOf(0, 0, 0, 0));
        auto& rm = ctx.registration();
        rm.setScanTransform("A", {"rigid6", {1, 0, 0, 0, 0, 0}});
        rm.setScanTransform("A", {"rigid6", {2, 0, 0, 0, 0, 0}});
        rm.setScanTransform("A", {"rigid6", {3, 0, 0, 0, 0, 0}});
        QVERIFY(ctx.undo().undo());
        QVERIFY(!ctx.undo().canUndo());                 // ein einziger Schritt
        QVERIFY(rm.registration("A") == nullptr);
    }

    void unchangedStateIsNotRecorded()
    {
        ApplicationContext ctx;
        ctx.transforms().set("A", poseOf(0, 0, 0, 0));
        ctx.registration().resetScan("A");               // gibt es nicht: keine Aenderung
        QVERIFY(!ctx.undo().canUndo());
    }

    void groupOperationIsOneStep()
    {
        ApplicationContext ctx;
        ctx.transforms().set("A", poseOf(0, 0, 0, 0));
        ctx.transforms().set("B", poseOf(1, 0, 0, 0));
        ctx.registration().createGroup("G", {"A", "B"});
        QVERIFY(ctx.undo().undo());
        QVERIFY(!ctx.undo().canUndo());
        QVERIFY(ctx.registration().groups().empty());
    }

    void worldDeltaMovesAndRotatesAboutPivot()
    {
        ApplicationContext ctx;
        ctx.transforms().set("A", poseOf(10, 20, 1, 0.0));
        auto& rm = ctx.registration();
        // Verschiebung: wirksame Lage wandert um d
        Matrix4d d = Matrix4d::Identity();
        d(0, 3) = 1.5; d(1, 3) = -2.0; d(2, 3) = 0.25;
        QVERIFY(rm.applyWorldDelta({"A"}, d).isEmpty());
        QVERIFY(near(rm.effective("A"), d * poseOf(10, 20, 1, 0.0)));
        // Drehung um Z um den Standpunkt: der Standpunkt bleibt, die Lage dreht sich
        const double a = 0.3;
        const Matrix4d rz = poseOf(0, 0, 0, a);
        const pc::base::Vec3d p = rm.origin("A");
        Matrix4d rot = rz;
        for (int i = 0; i < 3; ++i)
            rot(i, 3) = p[i] - (rz(i, 0) * p[0] + rz(i, 1) * p[1] + rz(i, 2) * p[2]);
        QVERIFY(rm.applyWorldDelta({"A"}, rot).isEmpty());
        QVERIFY((rm.origin("A") - p).norm() < 1e-9);
        QVERIFY(near(rm.effective("A"), rot * d * poseOf(10, 20, 1, 0.0)));
        // alles ist ein Schritt je Aufruf und laesst sich zuruecknehmen
        QVERIFY(ctx.undo().undo());
        QVERIFY(near(rm.effective("A"), d * poseOf(10, 20, 1, 0.0)));
    }

    void keepHorizontalBlocksTilt()
    {
        ApplicationContext ctx;
        ctx.transforms().set("A", poseOf(0, 0, 0, 0));
        ctx.transforms().set("B", poseOf(5, 0, 0, 0));
        auto& rm = ctx.registration();
        QVERIFY(rm.keepsHorizontal("A"));                         // Standard, auch ohne Eintrag
        Matrix4d tilt = Matrix4d::Identity();                     // Drehung um X
        const double w = 0.2;
        tilt(1, 1) = std::cos(w); tilt(1, 2) = -std::sin(w); tilt(2, 1) = std::sin(w); tilt(2, 2) = std::cos(w);
        const Matrix4d before = rm.effective("A");
        QCOMPARE(rm.applyWorldDelta({"A"}, tilt), QStringList{"A"});   // gesperrt: nicht bewegt, genannt
        QVERIFY(near(rm.effective("A"), before));
        rm.setKeepHorizontal({"A"}, false);
        QVERIFY(!rm.keepsHorizontal("A") && rm.keepsHorizontal("B"));
        QVERIFY(rm.applyWorldDelta({"A", "B"}, tilt) == QStringList{"B"});
        QVERIFY(near(rm.effective("A"), tilt * before));
        // mit Gruppe: die Lage wandert um d, egal was die Gruppe tut
        const QString g = rm.createGroup("G", {"A"});
        rm.setGroupTransform(g, {"rigid6", {1, 2, 3, 0, 0, 0.4}});
        const Matrix4d eff = rm.effective("A");
        Matrix4d d = Matrix4d::Identity();
        d(0, 3) = 0.5;
        QVERIFY(rm.applyWorldDelta({"A"}, d).isEmpty());
        QVERIFY(near(rm.effective("A"), d * eff, 1e-8));
    }

    void fixedScansAndGroups()
    {
        ApplicationContext ctx;
        ctx.transforms().set("A", poseOf(0, 0, 0, 0));
        ctx.transforms().set("B", poseOf(5, 0, 0, 0));
        auto& rm = ctx.registration();
        const core::TransformSpec move{"rigid6", {1, 0, 0, 0, 0, 0}};
        QVERIFY(!rm.isFixed("A"));
        rm.setFixed({"A"}, true);
        QVERIFY(rm.isFixed("A") && rm.isScanFixed("A") && !rm.isFixed("B"));
        QCOMPARE(rm.fixedScans(), QStringList{"A"});
        const Matrix4d before = rm.effective("A");
        QVERIFY(!rm.setScanTransform("A", move));              // gesperrt, Lage unveraendert
        QVERIFY(!rm.resetScan("A"));
        QVERIFY(near(rm.effective("A"), before));
        Matrix4d d = Matrix4d::Identity();
        d(0, 3) = 2.0;
        QCOMPARE(rm.applyWorldDelta({"A", "B"}, d), QStringList{"A"});    // A bleibt, B wandert
        QVERIFY(near(rm.effective("A"), before));
        QVERIFY(std::abs(rm.effective("B")(0, 3) - 7.0) < 1e-9);
        // Gruppe: festgehaltene Gruppe sperrt alle Mitglieder, ein festgehaltenes Mitglied sperrt die Gruppentransformation
        const QString g = rm.createGroup("G", {"B"});
        rm.setGroupFixed(g, true);
        QVERIFY(rm.isFixed("B") && !rm.isScanFixed("B"));
        QVERIFY(!rm.setScanTransform("B", move));
        QVERIFY(!rm.setGroupTransform(g, move));
        rm.setGroupFixed(g, false);
        QVERIFY(rm.setGroupTransform(g, move));
        rm.addToGroup(g, {"A"});
        QVERIFY(!rm.setGroupTransform(g, move));               // A ist festgehalten
        // Rueckgaengig
        const auto snap = rm.snapshot();
        rm.setFixed({"A"}, false);
        QVERIFY(!rm.isFixed("A"));
        rm.restoreSnapshot(snap);
        QVERIFY(rm.isFixed("A"));
        rm.forgetScan("A");
        QVERIFY(rm.fixedScans().isEmpty());
    }
};

QTEST_APPLESS_MAIN(TestRegistration)
#include "test_registration.moc"
