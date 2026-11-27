#include <QtTest>
#include <pc/base/Types.h>

class TestTypes : public QObject {
    Q_OBJECT
private slots:
    void bboxDefaultsToZero()
    {
        pc::base::BBox3d b;
        QCOMPARE(b.min.norm(), 0.0);
        QCOMPARE(b.max.norm(), 0.0);
    }

    void rgbDefaultsToRed()
    {
        pc::base::Rgb8 c;
        QCOMPARE(int(c.r), 255);
        QCOMPARE(int(c.g), 0);
        QCOMPARE(int(c.b), 0);
    }

    void matrixIdentityTimesVector()
    {
        pc::base::Matrix4d m = pc::base::Matrix4d::Identity();
        Eigen::Vector4d v(1, 2, 3, 1);
        QCOMPARE((m * v).isApprox(v), true);
    }
};

QTEST_APPLESS_MAIN(TestTypes)
#include "test_types.moc"
