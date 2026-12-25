#include "BarGlyphItem.h"

#include <QCache>
#include <QHash>
#include <QMutex>
#include <QMutexLocker>
#include <QPainter>
#include <QPainterPath>
#include <QPen>
#include <QQuickWindow>
#include <QSGSimpleTextureNode>
#include <QSGTexture>
#include <QSet>

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <tuple>

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr double kTwoPi = 2.0 * kPi;
constexpr double kRadToDeg = 180.0 / kPi;
constexpr int kGlyphCacheMaxEntries = 256;

struct GlyphCacheKey {
    QString kind;
    int pixW = 0;
    int pixH = 0;
    QRgb rgba = 0;
    int levelQ = 60;
    bool flag = false;

    bool operator==(const GlyphCacheKey &o) const
    {
        return std::tie(pixW, pixH, rgba, levelQ, flag, kind)
            == std::tie(o.pixW, o.pixH, o.rgba, o.levelQ, o.flag, o.kind);
    }

    bool operator!=(const GlyphCacheKey &o) const { return !(*this == o); }
};

size_t qHash(const GlyphCacheKey &k, size_t seed = 0) noexcept
{
    return qHashMulti(seed, k.kind, k.pixW, k.pixH, k.rgba, k.levelQ, k.flag);
}

struct GlyphImageCache {
    QMutex mutex;
    QCache<GlyphCacheKey, QImage> images{kGlyphCacheMaxEntries};
};

GlyphImageCache &glyphCache()
{
    static GlyphImageCache cache;
    return cache;
}

class GlyphTextureNode final : public QSGSimpleTextureNode
{
public:
    GlyphCacheKey cacheKey;
    QQuickWindow *textureWindow = nullptr;
};

int quantizeLevel(qreal level)
{
    if (std::isnan(level))
        return 0;
    const qreal clamped = std::clamp<qreal>(level, -1000.0, 1000.0);
    const int q = qRound(clamped * 20.0);
    if (clamped > 0.0 && q == 0)
        return 1;
    return q;
}

// Converts an HTML5 Canvas 2D clockwise arc (y-down, radians: 0=3h, +PI/2=6h,
// -PI/2=12h, PI=9h) into QPainterPath CCW degrees (0=3h, +90=12h, -90=6h).
void canvasArcToPath(QPainterPath &path,
                     qreal cx,
                     qreal cy,
                     qreal r,
                     qreal a0Rad,
                     qreal a1Rad,
                     bool moveToStart)
{
    const QRectF rect(cx - r, cy - r, r * 2.0, r * 2.0);
    const double diff = static_cast<double>(a1Rad) - static_cast<double>(a0Rad);

    double sweepRad = 0.0;
    if (diff >= kTwoPi - 1e-6) {
        sweepRad = kTwoPi;
    } else {
        sweepRad = std::fmod(diff, kTwoPi);
        if (sweepRad < 0.0)
            sweepRad += kTwoPi;
    }

    if (moveToStart && sweepRad >= kTwoPi - 1e-6) {
        path.addEllipse(rect);
        return;
    }

    const qreal startDeg = static_cast<qreal>(-static_cast<double>(a0Rad) * kRadToDeg);
    const qreal sweepDeg = static_cast<qreal>(-sweepRad * kRadToDeg);

    if (moveToStart)
        path.arcMoveTo(rect, startDeg);
    path.arcTo(rect, startDeg, sweepDeg);
}

enum class PathMode {
    OpenStroke,
    ClosedStroke,
    Fill,
    FillAndStroke,
};

const QSet<QString> &knownKindSet()
{
    static const QSet<QString> set(BarGlyphItem::allKinds().cbegin(),
                                   BarGlyphItem::allKinds().cend());
    return set;
}

} // namespace

const QStringList &BarGlyphItem::allKinds()
{
    static const QStringList list = {
        QStringLiteral("arch"),
        QStringLiteral("wifi"),
        QStringLiteral("bluetooth"),
        QStringLiteral("airplane"),
        QStringLiteral("moon"),
        QStringLiteral("sun"),
        QStringLiteral("nightshift"),
        QStringLiteral("coffee"),
        QStringLiteral("speaker"),
        QStringLiteral("airplayaudio"),
        QStringLiteral("record"),
        QStringLiteral("stoprec"),
        QStringLiteral("mic"),
        QStringLiteral("keyboard"),
        QStringLiteral("headphones"),
        QStringLiteral("monitor"),
        QStringLiteral("camera"),
        QStringLiteral("gamepad"),
        QStringLiteral("ethernet"),
        QStringLiteral("mouse"),
        QStringLiteral("phone"),
        QStringLiteral("play"),
        QStringLiteral("pause"),
        QStringLiteral("next"),
        QStringLiteral("prev"),
        QStringLiteral("note"),
        QStringLiteral("search"),
        QStringLiteral("cc"),
        QStringLiteral("volume"),
        QStringLiteral("bolt"),
        QStringLiteral("appstore"),
        QStringLiteral("folder"),
        QStringLiteral("layers"),
        QStringLiteral("clipboard"),
        QStringLiteral("smile"),
        QStringLiteral("doc"),
        QStringLiteral("link"),
        QStringLiteral("photo"),
        QStringLiteral("return"),
        QStringLiteral("dots"),
        QStringLiteral("lock"),
        QStringLiteral("shield"),
        QStringLiteral("power"),
        QStringLiteral("restart"),
        QStringLiteral("logout"),
        QStringLiteral("contrast"),
        QStringLiteral("check"),
        QStringLiteral("chevL"),
        QStringLiteral("chevR"),
        QStringLiteral("bell"),
        QStringLiteral("close"),
        QStringLiteral("gear"),
        QStringLiteral("m_about"),
        QStringLiteral("m_settings"),
        QStringLiteral("m_sleep"),
        QStringLiteral("m_restart"),
        QStringLiteral("m_power"),
        QStringLiteral("m_lock"),
        QStringLiteral("m_logout"),
    };
    return list;
}

bool BarGlyphItem::isKnownKind(const QString &kind)
{
    return knownKindSet().contains(kind);
}

BarGlyphItem::BarGlyphItem(QQuickItem *parent)
    : QQuickItem(parent)
{
    QQuickItem::setFlag(ItemHasContents, true);
    setImplicitWidth(18);
    setImplicitHeight(18);

    connect(this, &QQuickItem::widthChanged, this, &QQuickItem::update);
    connect(this, &QQuickItem::heightChanged, this, &QQuickItem::update);
}

void BarGlyphItem::setKind(const QString &kind)
{
    if (m_kind == kind)
        return;
    m_kind = kind;
    m_knownKind = isKnownKind(m_kind);
    emit kindChanged();
    update();
}

void BarGlyphItem::setColor(const QColor &color)
{
    if (m_color == color)
        return;
    m_color = color;
    emit colorChanged();
    update();
}

void BarGlyphItem::setLevel(qreal level)
{
    if (qFuzzyCompare(m_level + 1.0, level + 1.0))
        return;
    m_level = level;
    emit levelChanged();
    update();
}

void BarGlyphItem::setFlag(bool flag)
{
    if (m_flag == flag)
        return;
    m_flag = flag;
    emit flagChanged();
    update();
}

void BarGlyphItem::itemChange(ItemChange change, const ItemChangeData &value)
{
    QQuickItem::itemChange(change, value);
    if (change == ItemDevicePixelRatioHasChanged
        || change == ItemSceneChange
        || change == ItemVisibleHasChanged) {
        update();
    }
}

QSGNode *BarGlyphItem::updatePaintNode(QSGNode *oldNode, UpdatePaintNodeData *)
{
    QQuickWindow *win = window();
    if (!isVisible() || m_kind.isEmpty() || !m_knownKind || width() <= 0.0 || height() <= 0.0 || !win) {
        delete oldNode;
        return nullptr;
    }

    const qreal dpr = win->effectiveDevicePixelRatio();
    const int pixW = std::max(1, qRound(width() * dpr));
    const int pixH = std::max(1, qRound(height() * dpr));

    GlyphCacheKey key;
    key.kind = m_kind;
    key.pixW = pixW;
    key.pixH = pixH;
    key.rgba = m_color.rgba();
    key.levelQ = quantizeLevel(m_level);
    key.flag = m_flag;

    auto *node = static_cast<GlyphTextureNode *>(oldNode);
    if (!node) {
        node = new GlyphTextureNode();
        node->setOwnsTexture(true);
        node->setFiltering(QSGTexture::Linear);
    }

    if (!node->texture() || node->textureWindow != win || node->cacheKey != key) {
        auto &cache = glyphCache();
        QImage img;
        {
            QMutexLocker lock(&cache.mutex);
            if (const QImage *hit = cache.images.object(key))
                img = *hit;
        }
        if (img.isNull()) {
            img = renderGlyph(m_kind, pixW, pixH, m_color, m_level, m_flag);
            QMutexLocker lock(&cache.mutex);
            cache.images.insert(key, new QImage(img), 1);
        }

        QSGTexture *tex = win->createTextureFromImage(img, QQuickWindow::TextureCanUseAtlas);
        if (!tex) {
            delete node;
            return nullptr;
        }
        node->setTexture(tex);
        node->cacheKey = key;
        node->textureWindow = win;
    }

    const QRectF targetRect(0.0, 0.0, width(), height());
    if (node->rect() != targetRect)
        node->setRect(targetRect);

    return node;
}

QImage BarGlyphItem::renderGlyph(const QString &kind,
                                 int pixW,
                                 int pixH,
                                 const QColor &color,
                                 qreal level,
                                 bool flag)
{
    if (pixW <= 0 || pixH <= 0)
        return {};

    QImage img(pixW, pixH, QImage::Format_ARGB32_Premultiplied);
    img.fill(Qt::transparent);

    if (kind.isEmpty() || !isKnownKind(kind))
        return img;

    const qreal s = std::min(pixW, pixH) / 18.0;

    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing, true);
    const qreal ox = (pixW - 18.0 * s) * 0.5;
    const qreal oy = (pixH - 18.0 * s) * 0.5;
    p.translate(ox, oy);
    p.scale(s, s);

    QPen pen(color, 1.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
    QBrush brush(color);
    const QColor eraseColor(Qt::black);

    auto activePen = [&]() -> QPen {
        if (p.compositionMode() == QPainter::CompositionMode_DestinationOut) {
            QPen ep = pen;
            ep.setColor(eraseColor);
            return ep;
        }
        return pen;
    };

    auto activeBrush = [&]() -> QBrush {
        if (p.compositionMode() == QPainter::CompositionMode_DestinationOut)
            return QBrush(eraseColor);
        return brush;
    };

    auto dot = [&](qreal x, qreal y, qreal r) {
        QPainterPath pp;
        pp.addEllipse(QPointF(x, y), r, r);
        p.fillPath(pp, activeBrush());
    };

    auto ring = [&](qreal x, qreal y, qreal r, qreal a0 = 0.0, qreal a1 = kTwoPi) {
        QPainterPath pp;
        canvasArcToPath(pp, x, y, r, a0, a1, true);
        p.strokePath(pp, activePen());
    };

    auto seg = [&](qreal x1, qreal y1, qreal x2, qreal y2) {
        QPainterPath pp;
        pp.moveTo(x1, y1);
        pp.lineTo(x2, y2);
        p.strokePath(pp, activePen());
    };

    auto path = [&](std::initializer_list<qreal> pts, PathMode mode = PathMode::OpenStroke) {
        if (pts.size() < 2)
            return;
        QPainterPath pp;
        auto it = pts.begin();
        const qreal x0 = *it++;
        const qreal y0 = *it++;
        pp.moveTo(x0, y0);
        while (it != pts.end()) {
            const qreal x = *it++;
            if (it == pts.end())
                break;
            const qreal y = *it++;
            pp.lineTo(x, y);
        }
        if (mode != PathMode::OpenStroke)
            pp.closeSubpath();
        if (mode == PathMode::Fill || mode == PathMode::FillAndStroke)
            p.fillPath(pp, activeBrush());
        if (mode == PathMode::OpenStroke || mode == PathMode::ClosedStroke || mode == PathMode::FillAndStroke)
            p.strokePath(pp, activePen());
    };

    auto box = [&](qreal x, qreal y, qreal w, qreal h, qreal r, bool fill = false) {
        const qreal rad = std::min({r, w * 0.5, h * 0.5});
        QPainterPath pp;
        pp.addRoundedRect(QRectF(x, y, w, h), rad, rad);
        if (fill)
            p.fillPath(pp, activeBrush());
        else
            p.strokePath(pp, activePen());
    };

    auto filledArc = [&](qreal x, qreal y, qreal r, qreal a0, qreal a1) {
        QPainterPath pp;
        canvasArcToPath(pp, x, y, r, a0, a1, true);
        pp.closeSubpath();
        p.fillPath(pp, activeBrush());
    };

    auto slash = [&]() {
        p.setOpacity(1.0);
        p.setCompositionMode(QPainter::CompositionMode_DestinationOut);
        pen.setWidthF(2.6);
        seg(2.5, 2.5, 15.5, 15.5);
        p.setCompositionMode(QPainter::CompositionMode_SourceOver);
        pen.setWidthF(1.35);
        seg(2.5, 2.5, 15.5, 15.5);
    };

    const QString &k = kind;

    if (k == QLatin1String("arch")) {
        QPainterPath pp;
        pp.moveTo(9.0, 2.2);
        pp.quadTo(8.1, 4.8, 6.8, 7.2);
        pp.lineTo(8.4, 8.2);
        pp.lineTo(6.4, 7.9);
        pp.quadTo(4.8, 11.4, 3.0, 15.5);
        pp.quadTo(5.1, 14.3, 6.9, 14.1);
        pp.quadTo(6.8, 12.6, 7.5, 11.4);
        pp.quadTo(8.2, 10.2, 9.0, 10.2);
        pp.quadTo(9.8, 10.2, 10.5, 11.4);
        pp.quadTo(11.2, 12.6, 11.1, 14.1);
        pp.quadTo(12.9, 14.3, 15.0, 15.5);
        pp.quadTo(12.2, 9.4, 9.0, 2.2);
        pp.closeSubpath();
        p.fillPath(pp, brush);
        return img;
    }
    if (k == QLatin1String("wifi")) {
        constexpr qreal wr[] = {8.2, 5.5, 2.8};
        pen.setWidthF(1.7);
        for (int wi = 0; wi < 3; ++wi) {
            p.setOpacity(level >= 3 - wi ? 1.0 : 0.28);
            ring(9.0, 13.8, wr[wi], -0.75 * kPi, -0.25 * kPi);
        }
        p.setOpacity(level > 0.0 ? 1.0 : 0.28);
        dot(9.0, 14.0, 1.2);
        if (flag)
            slash();
        return img;
    }
    if (k == QLatin1String("bluetooth")) {
        pen.setWidthF(1.35);
        path({5.1, 5.8, 12.9, 12.1, 9.0, 15.6, 9.0, 2.4, 12.9, 5.9, 5.1, 12.2});
        if (flag)
            slash();
        return img;
    }
    if (k == QLatin1String("airplane")) {
        path({
            9.0, 2.2, 10.0, 4.6, 10.0, 6.8, 15.4, 10.6, 15.4, 12.0,
            10.0, 10.2, 10.0, 13.2, 12.3, 14.8, 12.3, 15.8, 9.0, 14.8,
            5.7, 15.8, 5.7, 14.8, 8.0, 13.2, 8.0, 10.2, 2.6, 12.0,
            2.6, 10.6, 8.0, 6.8, 8.0, 4.6
        }, PathMode::Fill);
        return img;
    }
    if (k == QLatin1String("moon")) {
        dot(8.8, 9.2, 5.2);
        p.setCompositionMode(QPainter::CompositionMode_DestinationOut);
        dot(11.4, 6.8, 3.9);
        return img;
    }
    if (k == QLatin1String("sun")) {
        const qreal lvSun = std::clamp<qreal>(level, 0.5, 3.0);
        const qreal sr = lvSun <= 1.5 ? 2.4 : 3.2;
        const qreal r1 = sr + (lvSun <= 1.5 ? 1.8 : 2.1);
        const qreal r2 = r1 + (lvSun <= 1.5 ? 0.9 : 1.7);
        dot(9.0, 9.0, sr);
        pen.setWidthF(lvSun <= 1.5 ? 1.45 : 1.55);
        for (int i = 0; i < 8; ++i) {
            const double a = i * kPi / 4.0;
            seg(9.0 + std::cos(a) * r1, 9.0 + std::sin(a) * r1,
                9.0 + std::cos(a) * r2, 9.0 + std::sin(a) * r2);
        }
        return img;
    }
    if (k == QLatin1String("nightshift")) {
        ring(9.0, 11.2, 3.5, kPi, 0.0);
        for (double ra : {-kPi / 2.0, -kPi / 2.0 - 0.65, -kPi / 2.0 + 0.65}) {
            seg(9.0 + std::cos(ra) * 5.2, 11.2 + std::sin(ra) * 5.2,
                9.0 + std::cos(ra) * 6.8, 11.2 + std::sin(ra) * 6.8);
        }
        seg(2.5, 11.2, 15.5, 11.2);
        seg(4.6, 14.0, 13.4, 14.0);
        return img;
    }
    if (k == QLatin1String("coffee")) {
        QPainterPath cup;
        cup.moveTo(3.5, 7.6);
        cup.lineTo(11.5, 7.6);
        cup.lineTo(11.5, 12.5);
        cup.quadTo(11.5, 14.5, 9.5, 14.5);
        cup.lineTo(5.5, 14.5);
        cup.quadTo(3.5, 14.5, 3.5, 12.5);
        cup.closeSubpath();
        p.strokePath(cup, pen);
        ring(11.5, 10.2, 2.2, -kPi / 2.0, kPi / 2.0);
        QPainterPath steam;
        steam.moveTo(6.0, 5.4);
        steam.quadTo(5.2, 4.0, 6.2, 2.6);
        steam.moveTo(9.0, 5.4);
        steam.quadTo(8.2, 4.0, 9.2, 2.6);
        p.strokePath(steam, pen);
        return img;
    }
    if (k == QLatin1String("speaker") || k == QLatin1String("volume")) {
        const qreal lv = (k == QLatin1String("volume")) ? 3.0 : level;
        pen.setWidthF(1.1);
        path({2.4, 7.2, 4.7, 7.2, 8.2, 4.1, 8.2, 13.9, 4.7, 10.8, 2.4, 10.8}, PathMode::FillAndStroke);
        pen.setWidthF(1.35);
        if (lv <= 0.0) {
            seg(11.0, 6.8, 15.2, 11.2);
            seg(15.2, 6.8, 11.0, 11.2);
        } else if (lv >= 2.0) {
            ring(8.6, 9.0, 2.7, -0.35 * kPi, 0.35 * kPi);
            if (lv >= 2.5)
                ring(8.6, 9.0, 5.0, -0.37 * kPi, 0.37 * kPi);
            if (lv >= 3.0)
                ring(8.6, 9.0, 7.2, -0.38 * kPi, 0.38 * kPi);
        }
        return img;
    }
    if (k == QLatin1String("airplayaudio")) {
        pen.setWidthF(1.35);
        for (qreal r : {2.9, 5.1, 7.3})
            ring(9.0, 9.8, r, 0.78 * kPi, 2.22 * kPi);
        pen.setWidthF(1.2);
        path({9.0, 10.6, 6.2, 15.0, 11.8, 15.0}, PathMode::FillAndStroke);
        return img;
    }
    if (k == QLatin1String("record")) {
        ring(9.0, 9.0, 6.4);
        dot(9.0, 9.0, 3.0);
        return img;
    }
    if (k == QLatin1String("stoprec")) {
        ring(9.0, 9.0, 6.4);
        box(6.4, 6.4, 5.2, 5.2, 1.0, true);
        return img;
    }
    if (k == QLatin1String("mic")) {
        box(7.1, 2.5, 3.8, 7.0, 1.9);
        ring(9.0, 7.6, 4.0, 0.0, kPi);
        seg(9.0, 11.6, 9.0, 15.2);
        seg(6.2, 15.2, 11.8, 15.2);
        if (flag)
            slash();
        return img;
    }
    if (k == QLatin1String("keyboard")) {
        box(2.2, 4.5, 13.6, 9.0, 1.8);
        for (qreal c : {4.6, 7.5, 10.5, 13.4}) {
            seg(c - 0.3, 7.2, c + 0.3, 7.2);
            seg(c - 0.3, 9.4, c + 0.3, 9.4);
        }
        seg(5.8, 11.5, 12.2, 11.5);
        return img;
    }
    if (k == QLatin1String("headphones")) {
        QPainterPath band;
        band.moveTo(3.2, 11.2);
        band.lineTo(3.2, 9.2);
        canvasArcToPath(band, 9.0, 9.2, 5.8, kPi, 0.0, false);
        band.lineTo(14.8, 11.2);
        p.strokePath(band, pen);
        box(2.5, 9.8, 2.4, 4.8, 1.1, true);
        box(13.1, 9.8, 2.4, 4.8, 1.1, true);
        return img;
    }
    if (k == QLatin1String("monitor")) {
        box(2.4, 3.4, 13.2, 8.8, 1.4);
        seg(9.0, 12.2, 9.0, 14.8);
        seg(5.8, 14.8, 12.2, 14.8);
        return img;
    }
    if (k == QLatin1String("camera")) {
        box(2.5, 5.2, 13.0, 9.4, 1.8);
        path({5.8, 5.2, 6.8, 3.4, 11.2, 3.4, 12.2, 5.2});
        ring(9.0, 9.9, 2.5);
        return img;
    }
    if (k == QLatin1String("gamepad")) {
        QPainterPath pp;
        pp.moveTo(5.6, 5.6);
        pp.lineTo(12.4, 5.6);
        pp.quadTo(14.6, 5.6, 15.2, 9.0);
        pp.quadTo(15.6, 12.8, 13.8, 13.2);
        pp.quadTo(12.4, 13.4, 11.4, 11.2);
        pp.lineTo(6.6, 11.2);
        pp.quadTo(5.6, 13.4, 4.2, 13.2);
        pp.quadTo(2.4, 12.8, 2.8, 9.0);
        pp.quadTo(3.4, 5.6, 5.6, 5.6);
        pp.closeSubpath();
        p.strokePath(pp, pen);
        seg(4.6, 8.6, 7.0, 8.6);
        seg(5.8, 7.4, 5.8, 9.8);
        dot(11.4, 9.3, 0.75);
        dot(13.0, 7.9, 0.75);
        return img;
    }
    if (k == QLatin1String("ethernet")) {
        path({5.6, 5.4, 2.5, 9.0, 5.6, 12.6});
        path({12.4, 5.4, 15.5, 9.0, 12.4, 12.6});
        for (qreal x : {6.6, 9.0, 11.4})
            dot(x, 9.0, 0.85);
        return img;
    }
    if (k == QLatin1String("mouse")) {
        box(5.0, 2.6, 8.0, 12.8, 4.0);
        box(8.2, 4.8, 1.6, 3.0, 0.8, true);
        return img;
    }
    if (k == QLatin1String("phone")) {
        box(4.8, 2.2, 8.4, 13.6, 1.6);
        seg(7.6, 4.2, 10.4, 4.2);
        dot(9.0, 13.5, 0.8);
        return img;
    }
    if (k == QLatin1String("play")) {
        pen.setWidthF(1.6);
        path({5.2, 4.0, 14.0, 9.0, 5.2, 14.0}, PathMode::FillAndStroke);
        return img;
    }
    if (k == QLatin1String("pause")) {
        box(4.8, 4.0, 2.8, 10.0, 1.0, true);
        box(10.4, 4.0, 2.8, 10.0, 1.0, true);
        return img;
    }
    if (k == QLatin1String("next")) {
        pen.setWidthF(1.4);
        path({2.0, 4.6, 8.2, 9.0, 2.0, 13.4}, PathMode::FillAndStroke);
        path({9.8, 4.6, 16.0, 9.0, 9.8, 13.4}, PathMode::FillAndStroke);
        return img;
    }
    if (k == QLatin1String("prev")) {
        pen.setWidthF(1.4);
        path({16.0, 4.6, 9.8, 9.0, 16.0, 13.4}, PathMode::FillAndStroke);
        path({8.2, 4.6, 2.0, 9.0, 8.2, 13.4}, PathMode::FillAndStroke);
        return img;
    }
    if (k == QLatin1String("note")) {
        dot(5.4, 13.2, 1.9);
        dot(12.6, 11.8, 1.9);
        seg(7.0, 13.2, 7.0, 4.6);
        seg(14.2, 11.8, 14.2, 3.2);
        pen.setWidthF(2.2);
        seg(7.0, 4.6, 14.2, 3.2);
        return img;
    }
    if (k == QLatin1String("search")) {
        pen.setWidthF(1.45);
        ring(7.6, 7.6, 4.9);
        seg(11.2, 11.2, 15.5, 15.5);
        return img;
    }
    if (k == QLatin1String("cc")) {
        pen.setWidthF(1.25);
        box(2.0, 2.7, 14.0, 5.4, 2.7);
        dot(4.8, 5.4, 1.75);
        box(2.0, 9.9, 14.0, 5.4, 2.7, true);
        p.setCompositionMode(QPainter::CompositionMode_DestinationOut);
        dot(13.2, 12.6, 1.85);
        return img;
    }
    if (k == QLatin1String("bolt")) {
        path({10.2, 2.2, 4.4, 9.8, 8.8, 9.8, 7.8, 15.8, 13.6, 8.2, 9.2, 8.2}, PathMode::Fill);
        return img;
    }
    if (k == QLatin1String("appstore")) {
        seg(9.7, 3.2, 3.8, 13.8);
        seg(3.0, 11.4, 15.0, 11.4);
        p.setCompositionMode(QPainter::CompositionMode_DestinationOut);
        pen.setWidthF(3.2);
        seg(8.3, 3.2, 14.2, 13.8);
        p.setCompositionMode(QPainter::CompositionMode_SourceOver);
        pen.setWidthF(1.5);
        seg(8.3, 3.2, 14.2, 13.8);
        return img;
    }
    if (k == QLatin1String("folder")) {
        QPainterPath pp;
        pp.moveTo(3.6, 4.2);
        pp.lineTo(7.2, 4.2);
        pp.lineTo(8.6, 5.8);
        pp.lineTo(14.4, 5.8);
        pp.quadTo(15.5, 5.8, 15.5, 6.9);
        pp.lineTo(15.5, 13.0);
        pp.quadTo(15.5, 14.1, 14.4, 14.1);
        pp.lineTo(3.6, 14.1);
        pp.quadTo(2.5, 14.1, 2.5, 13.0);
        pp.lineTo(2.5, 5.3);
        pp.quadTo(2.5, 4.2, 3.6, 4.2);
        pp.closeSubpath();
        p.strokePath(pp, pen);
        return img;
    }
    if (k == QLatin1String("layers")) {
        path({9.0, 3.0, 15.0, 6.2, 9.0, 9.4, 3.0, 6.2}, PathMode::ClosedStroke);
        path({3.0, 9.2, 9.0, 12.4, 15.0, 9.2});
        path({3.0, 12.2, 9.0, 15.4, 15.0, 12.2});
        return img;
    }
    if (k == QLatin1String("clipboard")) {
        box(4.2, 4.0, 9.6, 11.5, 1.4);
        p.setCompositionMode(QPainter::CompositionMode_DestinationOut);
        box(6.2, 2.4, 5.6, 2.8, 1.0, true);
        p.setCompositionMode(QPainter::CompositionMode_SourceOver);
        box(6.6, 2.6, 4.8, 2.4, 0.8);
        return img;
    }
    if (k == QLatin1String("smile")) {
        ring(9.0, 9.0, 6.2);
        dot(6.8, 7.5, 0.85);
        dot(11.2, 7.5, 0.85);
        ring(9.0, 9.2, 3.2, 0.18 * kPi, 0.82 * kPi);
        return img;
    }
    if (k == QLatin1String("doc")) {
        path({4.0, 2.5, 10.5, 2.5, 14.0, 6.0, 14.0, 15.5, 4.0, 15.5}, PathMode::ClosedStroke);
        path({10.5, 2.5, 10.5, 6.0, 14.0, 6.0});
        seg(6.4, 9.5, 11.6, 9.5);
        seg(6.4, 12.2, 10.2, 12.2);
        return img;
    }
    if (k == QLatin1String("link")) {
        p.translate(9.0, 9.0);
        p.rotate(-45.0);
        ring(-3.6, 0.0, 2.2, kPi / 2.0, 1.5 * kPi);
        seg(-3.6, -2.2, -0.8, -2.2);
        seg(-3.6, 2.2, -0.8, 2.2);
        ring(3.6, 0.0, 2.2, -kPi / 2.0, kPi / 2.0);
        seg(3.6, 2.2, 0.8, 2.2);
        seg(3.6, -2.2, 0.8, -2.2);
        seg(-2.2, 0.0, 2.2, 0.0);
        return img;
    }
    if (k == QLatin1String("photo")) {
        box(2.8, 3.5, 12.4, 11.0, 1.6);
        path({3.2, 13.0, 7.2, 8.8, 10.0, 11.6, 12.2, 9.4, 14.8, 13.0});
        dot(6.2, 6.6, 1.0);
        return img;
    }
    if (k == QLatin1String("return")) {
        path({14.2, 4.5, 14.2, 10.5, 4.5, 10.5});
        path({7.2, 7.8, 4.2, 10.5, 7.2, 13.2});
        return img;
    }
    if (k == QLatin1String("dots")) {
        for (qreal x : {4.2, 9.0, 13.8})
            dot(x, 9.0, 1.3);
        return img;
    }
    if (k == QLatin1String("lock")) {
        box(4.2, 8.2, 9.6, 7.2, 1.4);
        QPainterPath shackle;
        shackle.moveTo(6.0, 8.2);
        shackle.lineTo(6.0, 5.8);
        canvasArcToPath(shackle, 9.0, 5.8, 3.0, kPi, 0.0, false);
        shackle.lineTo(12.0, 8.2);
        p.strokePath(shackle, pen);
        dot(9.0, 11.8, 1.0);
        return img;
    }
    if (k == QLatin1String("shield")) {
        QPainterPath pp;
        pp.moveTo(9.0, 1.6);
        pp.cubicTo(11.0, 3.0, 13.4, 3.6, 15.4, 3.8);
        pp.lineTo(15.4, 8.4);
        pp.cubicTo(15.4, 12.4, 12.8, 15.0, 9.0, 16.6);
        pp.cubicTo(5.2, 15.0, 2.6, 12.4, 2.6, 8.4);
        pp.lineTo(2.6, 3.8);
        pp.cubicTo(4.6, 3.6, 7.0, 3.0, 9.0, 1.6);
        pp.closeSubpath();
        p.fillPath(pp, brush);
        return img;
    }
    if (k == QLatin1String("power")) {
        ring(9.0, 9.5, 5.5, -0.32 * kPi, 1.32 * kPi);
        seg(9.0, 2.5, 9.0, 8.5);
        return img;
    }
    if (k == QLatin1String("restart")) {
        ring(9.0, 9.0, 5.4, -0.25 * kPi, 1.45 * kPi);
        path({12.8, 3.6, 13.4, 6.2, 10.8, 5.8});
        return img;
    }
    if (k == QLatin1String("logout")) {
        path({9.5, 3.2, 4.2, 3.2, 4.2, 14.8, 9.5, 14.8});
        seg(8.0, 9.0, 14.8, 9.0);
        path({12.2, 6.2, 15.0, 9.0, 12.2, 11.8});
        return img;
    }
    if (k == QLatin1String("contrast")) {
        pen.setWidthF(1.75);
        ring(9.0, 9.0, 6.2);
        filledArc(9.0, 9.0, 4.3, kPi / 2.0, 1.5 * kPi);
        return img;
    }
    if (k == QLatin1String("check")) {
        path({3.8, 9.4, 7.4, 13.0, 14.2, 5.2});
        return img;
    }
    if (k == QLatin1String("chevL")) {
        path({11.2, 4.2, 6.2, 9.0, 11.2, 13.8});
        return img;
    }
    if (k == QLatin1String("chevR")) {
        path({6.8, 4.2, 11.8, 9.0, 6.8, 13.8});
        return img;
    }
    if (k == QLatin1String("bell")) {
        seg(9.0, 2.2, 9.0, 2.8);
        QPainterPath body;
        body.moveTo(5.4, 6.4);
        canvasArcToPath(body, 9.0, 6.4, 3.6, kPi, 0.0, false);
        body.quadTo(12.6, 10.4, 14.6, 12.6);
        body.lineTo(3.4, 12.6);
        body.quadTo(5.4, 10.4, 5.4, 6.4);
        body.closeSubpath();
        p.strokePath(body, pen);
        ring(9.0, 13.2, 1.6, 0.0, kPi);
        return img;
    }
    if (k == QLatin1String("close")) {
        seg(4.5, 4.5, 13.5, 13.5);
        seg(13.5, 4.5, 4.5, 13.5);
        return img;
    }
    if (k == QLatin1String("gear")) {
        ring(9.0, 9.0, 2.3);
        ring(9.0, 9.0, 4.5);
        for (int gi = 0; gi < 8; ++gi) {
            const double ga = gi * kPi / 4.0;
            seg(9.0 + std::cos(ga) * 4.7,
                9.0 + std::sin(ga) * 4.7,
                9.0 + std::cos(ga) * 6.4,
                9.0 + std::sin(ga) * 6.4);
        }
        return img;
    }
    if (k == QLatin1String("m_about")) {
        QPainterPath pp;
        pp.moveTo(6.4, 6.8);
        canvasArcToPath(pp, 9.0, 5.2, 2.6, kPi, 0.0, false);
        pp.quadTo(13.2, 9.6, 13.0, 13.2);
        pp.quadTo(9.0, 15.2, 5.0, 13.2);
        pp.quadTo(4.8, 9.6, 6.4, 6.8);
        pp.closeSubpath();
        p.strokePath(pp, pen);
        ring(9.0, 11.4, 2.2, kPi, 0.0);
        dot(9.0, 5.6, 0.85);
        return img;
    }
    if (k == QLatin1String("m_settings")) {
        ring(9.0, 9.0, 6.2);
        ring(9.0, 9.0, 3.2);
        filledArc(9.0, 9.0, 3.2, -kPi / 2.0, kPi / 2.0);
        return img;
    }
    if (k == QLatin1String("m_sleep")) {
        ring(9.0, 9.0, 6.2);
        filledArc(9.0, 9.0, 6.2, 0.0, kPi);
        return img;
    }
    if (k == QLatin1String("m_restart")) {
        path({13.2, 4.0, 4.4, 9.0, 13.2, 14.0}, PathMode::FillAndStroke);
        return img;
    }
    if (k == QLatin1String("m_power")) {
        ring(9.0, 9.5, 5.2, -0.32 * kPi, 1.32 * kPi);
        seg(9.0, 2.6, 9.0, 8.4);
        return img;
    }
    if (k == QLatin1String("m_lock")) {
        box(4.4, 8.2, 9.2, 7.0, 1.4);
        QPainterPath shackle;
        shackle.moveTo(6.2, 8.2);
        shackle.lineTo(6.2, 5.8);
        canvasArcToPath(shackle, 9.0, 5.8, 2.8, kPi, 0.0, false);
        shackle.lineTo(11.8, 8.2);
        p.strokePath(shackle, pen);
        dot(9.0, 11.7, 1.0);
        return img;
    }
    if (k == QLatin1String("m_logout")) {
        ring(9.0, 9.0, 6.2);
        ring(9.0, 7.0, 1.9);
        ring(9.0, 14.2, 3.8, -0.82 * kPi, -0.18 * kPi);
        return img;
    }

    return img;
}
