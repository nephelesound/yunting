// Material You scheme tests: Tonal Spot tokens + KDE palette contrast & naming.
#include "../materialyou.h"

#include <KConfig>
#include <KConfigGroup>
#include <QTemporaryDir>
#include <QTest>
#include <algorithm>
#include <cmath>

using namespace Qt::StringLiterals;

namespace {
QColor colorAt(const KConfigGroup &g, const char *key)
{
    const QStringList rgb = g.readEntry(key, QString()).split(u',');
    return rgb.size() == 3 ? QColor(rgb[0].toInt(), rgb[1].toInt(), rgb[2].toInt()) : QColor();
}
double luminance(const QColor &c)
{
    const auto ch = [](double v) { return v <= 0.04045 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4); };
    return 0.2126 * ch(c.redF()) + 0.7152 * ch(c.greenF()) + 0.0722 * ch(c.blueF());
}
double contrast(const QColor &a, const QColor &b) { return (std::max(luminance(a), luminance(b)) + 0.05) / (std::min(luminance(a), luminance(b)) + 0.05); }
} // namespace

class MaterialYouTest : public QObject {
    Q_OBJECT
private slots:
    void schemeMatchesMaterial3Baseline()
    {
        struct Check { const QColor MaterialYou::Scheme::*field; const char *light; const char *dark; };
        const Check checks[] = {
            {&MaterialYou::Scheme::primary, "#226487", "#92cef6"}, {&MaterialYou::Scheme::onPrimary, "#ffffff", "#00344c"},
            {&MaterialYou::Scheme::primaryContainer, "#c7e7ff", "#004c6c"}, {&MaterialYou::Scheme::onPrimaryContainer, "#004c6c", "#c7e7ff"},
            {&MaterialYou::Scheme::surface, "#f6fafe", "#101417"}, {&MaterialYou::Scheme::surfaceDim, "#d7dadf", "#101417"},
            {&MaterialYou::Scheme::surfaceBright, "#f6fafe", "#353a3d"}, {&MaterialYou::Scheme::surfaceContainerLowest, "#ffffff", "#0a0f12"},
            {&MaterialYou::Scheme::surfaceContainerLow, "#f1f4f9", "#181c20"}, {&MaterialYou::Scheme::surfaceContainer, "#ebeef3", "#1c2024"},
            {&MaterialYou::Scheme::surfaceContainerHigh, "#e5e8ed", "#262a2e"}, {&MaterialYou::Scheme::surfaceContainerHighest, "#dfe3e7", "#313539"},
            {&MaterialYou::Scheme::onSurface, "#181c20", "#dfe3e7"}, {&MaterialYou::Scheme::onSurfaceVariant, "#41484d", "#c1c7ce"},
            {&MaterialYou::Scheme::outline, "#71787e", "#8b9198"}, {&MaterialYou::Scheme::outlineVariant, "#c1c7ce", "#41484d"},
            {&MaterialYou::Scheme::secondary, "#4f616e", "#b6c9d8"}, {&MaterialYou::Scheme::secondaryContainer, "#d2e5f5", "#374955"},
            {&MaterialYou::Scheme::tertiary, "#62597c", "#ccc0e9"},
        };
        const MaterialYou::Scheme light = MaterialYou::schemeFor(QColor("#3daee9"), false), dark = MaterialYou::schemeFor(QColor("#3daee9"), true);
        for (const auto &c : checks) { QCOMPARE((light.*c.field).name(), QString::fromLatin1(c.light)); QCOMPARE((dark.*c.field).name(), QString::fromLatin1(c.dark)); }
    }
    void kdeSchemeMapsMaterialRoles()
    {
        const MaterialYou::Scheme light = MaterialYou::schemeFor(QColor("#3daee9"), false), dark = MaterialYou::schemeFor(QColor("#3daee9"), true);
        QTemporaryDir d; QVERIFY(d.isValid());
        const QString lp = d.filePath(QStringLiteral("light.colors")), dp = d.filePath(QStringLiteral("dark.colors"));
        QCOMPARE(MaterialYou::writeKdeScheme(light, false, lp), lp); QCOMPARE(MaterialYou::writeKdeScheme(dark, true, dp), dp);
        KConfig lc(lp, KConfig::SimpleConfig), dc(dp, KConfig::SimpleConfig);
        const auto at = [](KConfig &cfg, const char *g, const char *k) { return colorAt(cfg.group(QString::fromLatin1(g)), k).name(); };
        QVERIFY(at(lc, "Colors:View", "BackgroundNormal") == light.surfaceBright.name() && at(lc, "Colors:Window", "BackgroundNormal") == light.surfaceContainer.name()
                && at(lc, "Colors:Button", "BackgroundNormal") == light.surfaceContainerHigh.name() && at(lc, "Colors:Header", "BackgroundNormal") == light.surfaceContainer.name()
                && at(lc, "Colors:Selection", "BackgroundNormal") == light.primary.name() && at(lc, "Colors:Selection", "ForegroundNormal") == light.onPrimary.name()
                && at(lc, "Colors:View", "ForegroundNormal") == light.onSurface.name() && at(dc, "Colors:View", "BackgroundNormal") == dark.surfaceDim.name()
                && at(dc, "Colors:Window", "BackgroundNormal") == dark.surfaceContainer.name());
    }
    void writtenSchemesAreReadable_data()
    {
        QTest::addColumn<QColor>("seed"); QTest::addColumn<bool>("dark");
        for (const auto &[name, seed] : std::initializer_list<std::pair<const char *, QColor>>{
                 {"breeze-blue", QColor("#3daee9")}, {"red", QColor("#e93d58")}, {"yellow", QColor("#f6c013")}, {"green", QColor("#27ae60")}, {"grey", QColor("#7f8c8d")}}) {
            QTest::addRow("%s-light", name) << seed << false; QTest::addRow("%s-dark", name) << seed << true;
        }
    }
    void writtenSchemesAreReadable()
    {
        QFETCH(QColor, seed); QFETCH(bool, dark);
        QTemporaryDir d; QVERIFY(d.isValid());
        const QString path = d.filePath(QStringLiteral("scheme.colors"));
        MaterialYou::writeKdeScheme(MaterialYou::schemeFor(seed, dark), dark, path);
        KConfig cfg(path, KConfig::SimpleConfig);
        for (const char *name : {"Colors:View", "Colors:Window", "Colors:Header", "Colors:Header][Inactive",
                                 "Colors:Button", "Colors:Tooltip", "Colors:Selection", "Colors:Complementary"}) {
            const KConfigGroup g = cfg.group(QString::fromLatin1(name)); QVERIFY2(g.exists(), name);
            const QColor bg = colorAt(g, "BackgroundNormal"); QVERIFY2(bg.isValid(), name);
            for (const char *key : {"ForegroundNormal", "ForegroundInactive", "ForegroundNegative", "ForegroundLink"}) {
                const double ratio = contrast(colorAt(g, key), bg);
                QVERIFY2(ratio >= 4.5, qPrintable(QStringLiteral("%1 %2 %3:1").arg(QLatin1String(name), QLatin1String(key)).arg(ratio)));
            }
        }
        const QColor base = colorAt(cfg.group(QStringLiteral("Colors:Header")), "BackgroundNormal"), text = colorAt(cfg.group(QStringLiteral("Colors:View")), "ForegroundNormal");
        const auto over = [&](double a) { return QColor::fromRgbF(text.redF() * a + base.redF() * (1 - a), text.greenF() * a + base.greenF() * (1 - a), text.blueF() * a + base.blueF() * (1 - a)); };
        QVERIFY(contrast(over(0.65), base) >= 4.5 && contrast(over(0.5), base) >= 3.0);
        const double window = colorAt(cfg.group(QStringLiteral("Colors:Window")), "BackgroundNormal").lightnessF();
        QVERIFY(dark ? window < 0.2 : window > 0.85);
    }
    void statusColorsKeepTheirMeaning()
    {
        for (const bool dark : {false, true}) {
            const MaterialYou::Scheme s = MaterialYou::schemeFor(QColor("#3daee9"), dark);
            const int neg = s.negative.hslHue(), pos = s.positive.hslHue();
            QVERIFY2(neg < 30 || neg > 330, qPrintable(QString::number(neg)));
            QVERIFY2(pos > 80 && pos < 170, qPrintable(QString::number(pos)));
        }
    }
    void recognizesMaterialYouSchemeNames()
    {
        QVERIFY(MaterialYou::schemeNameIsMaterialYou(u"MaterialYouLight"_s) && MaterialYou::schemeNameIsMaterialYou(u"MaterialYouDark2"_s)
                && MaterialYou::schemeNameIsMaterialYou(u"Material You Light"_s) && !MaterialYou::schemeNameIsMaterialYou(u"BreezeLight"_s)
                && !MaterialYou::schemeNameIsMaterialYou(QString()));
    }
};

QTEST_GUILESS_MAIN(MaterialYouTest)
#include "materialyou_test.moc"
