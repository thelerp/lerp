// LerpKit fallback dialog used when the shell portal socket is unavailable.
#include "dialog_options.h"

#include <lerp/kit/LerpKit.hpp>

#include <QCoreApplication>
#include <QGuiApplication>
#include <QPointer>
#include <QScreen>
#include <QString>
#include <QStringList>
#include <QTextStream>
#include <QTimer>

namespace {

using namespace lerp::kit;

IconId iconForKind(const QString& rawKind) {
  const QString k = rawKind.trimmed().toLower();
  if (k == QLatin1String("anr")) return IconId::Power;
  if (k == QLatin1String("safemode")) return IconId::ShieldLock;
  if (k == QLatin1String("permission")) return IconId::Shield;
  return IconId::Info;
}

bool isDestructiveLabel(const QString& label) {
  const QString s = label.trimmed().toLower();
  return s == QLatin1String("terminate") || s == QLatin1String("kill")
      || s == QLatin1String("force quit") || s == QLatin1String("delete")
      || s == QLatin1String("destroy") || s == QLatin1String("remove");
}

bool isSecondaryLabel(const QString& label) {
  const QString s = label.trimmed().toLower();
  return s == QLatin1String("deny") || s == QLatin1String("cancel")
      || s == QLatin1String("no") || s == QLatin1String("wait")
      || s == QLatin1String("close") || s == QLatin1String("dismiss")
      || s == QLatin1String("reject") || s == QLatin1String("block");
}

bool isPrimaryLabel(const QString& label) {
  const QString s = label.trimmed().toLower();
  return s == QLatin1String("allow") || s == QLatin1String("allow once")
      || s == QLatin1String("allow always") || s == QLatin1String("ok")
      || s == QLatin1String("accept") || s == QLatin1String("confirm")
      || s == QLatin1String("yes") || s == QLatin1String("continue")
      || s == QLatin1String("grant") || s == QLatin1String("enable")
      || s == QLatin1String("open") || s == QLatin1String("save");
}

int choosePrimaryIndex(const QStringList& buttons) {
  for (int i = 0; i < buttons.size(); ++i) {
    if (isPrimaryLabel(buttons.at(i))) return i;
  }
  if (buttons.size() == 1 && !isDestructiveLabel(buttons.at(0))) return 0;
  for (int i = buttons.size() - 1; i >= 0; --i) {
    if (!isSecondaryLabel(buttons.at(i)) && !isDestructiveLabel(buttons.at(i))) return i;
  }
  return -1;
}

} // namespace

int main(int argc, char* argv[]) {
  lerp::kit::configureProcessDefaults();
  QCoreApplication::setApplicationName(QStringLiteral("Lerp Dialog"));
  QCoreApplication::setOrganizationName(QStringLiteral("Lerp"));
  QGuiApplication::setDesktopFileName(QStringLiteral("org.lerp.Dialog"));

  QGuiApplication app(argc, argv);
  const DialogOptions opts = parseDialogOptions(app.arguments(), 1, true);

  QSize screenSize(1280, 720);
  if (QScreen* primary = QGuiApplication::primaryScreen()) {
    const QRect geom = primary->geometry();
    if (geom.width() > 0 && geom.height() > 0) screenSize = geom.size();
  }

  WindowConfig cfg;
  cfg.title = opts.title;
  cfg.appId = QStringLiteral("org.lerp.Dialog");
  cfg.width = screenSize.width();
  cfg.height = screenSize.height();
  cfg.minWidth = 440;
  cfg.minHeight = 240;
  cfg.frameless = true;
  cfg.showHeader = false;
  cfg.frameBgRole = ColorRole::Transparent;
  cfg.layerShell.enabled = true;
  cfg.layerShell.layerNamespace = QStringLiteral("lerp-dialog");
  cfg.layerShell.layer = LayerPlane::Overlay;
  cfg.layerShell.anchorTop = true;
  cfg.layerShell.anchorBottom = true;
  cfg.layerShell.anchorLeft = true;
  cfg.layerShell.anchorRight = true;
  cfg.layerShell.exclusiveZone = -1;
  cfg.layerShell.keyboard = LayerKeyboard::Exclusive;

  Window win(cfg);

  bool decided = false;
  QPointer<Window> safeWin(&win);

  QObject::connect(&win, &Window::closed, &win, [&decided, &app]() {
    if (!decided) {
      decided = true;
      app.exit(1);
    }
  });

  const int primaryIdx = choosePrimaryIndex(opts.buttons);
  AlertDialogSpec spec;
  spec.icon = iconForKind(opts.kind);
  spec.heading = opts.title;
  spec.body = opts.text;
  spec.width = 440.0;

  for (int i = 0; i < opts.buttons.size(); ++i) {
    const QString& label = opts.buttons.at(i);
    RowTone tone = RowTone::Default;
    if (isDestructiveLabel(label)) {
      tone = RowTone::Destructive;
    } else if (i == primaryIdx) {
      tone = RowTone::Suggested;
    }
    spec.responses.push_back(AlertResponse{
        .id = label,
        .label = label,
        .tone = tone,
        .isDefault = (i == primaryIdx),
    });
  }

  spec.onResponse = [&decided, &app, safeWin](const QString& responseId) {
    if (decided) return;
    decided = true;
    if (!responseId.isEmpty()) {
      QTextStream out(stdout);
      out << responseId << '\n';
      out.flush();
      if (safeWin) safeWin->close();
      app.exit(0);
    } else {
      if (safeWin) safeWin->close();
      app.exit(1);
    }
  };

  win.show();
  QTimer::singleShot(0, &win, [safeWin, &app, &decided, opts, spec = std::move(spec)]() mutable {
    if (!safeWin || decided) return;
    if (!opts.app.isEmpty() || !opts.hint.isEmpty()) {
      auto* extraCol = new FlexItem(FlexDirection::Column);
      extraCol->setSpacing(Tokens::Space::Xs);
      if (!opts.app.isEmpty()) {
        auto* appLbl = new Label();
        appLbl->setText(opts.app);
        appLbl->setFontSize(Tokens::Type::Caption);
        appLbl->setFontWeight(QFont::Medium);
        appLbl->setColorRole(ColorRole::TextSecondary);
        appLbl->setTextAlign(TextAlign::Center);
        extraCol->addChild(appLbl, 0.0);
      }
      if (!opts.hint.isEmpty()) {
        auto* hintLbl = new Label();
        hintLbl->setText(opts.hint);
        hintLbl->setFontSize(Tokens::Type::Caption);
        hintLbl->setColorRole(ColorRole::TextMuted);
        hintLbl->setTextAlign(TextAlign::Center);
        hintLbl->setWrap(true);
        hintLbl->setMaxLines(3);
        extraCol->addChild(hintLbl, 0.0);
      }
      spec.extraChild = extraCol;
    }
    const QList<QQuickItem*> beforeChildren =
        safeWin->contentItem() ? safeWin->contentItem()->childItems() : QList<QQuickItem*>{};
    showAlertDialog(safeWin, spec);
    QQuickItem* overlayCard = nullptr;
    if (safeWin && safeWin->contentItem()) {
      const QList<QQuickItem*> afterChildren = safeWin->contentItem()->childItems();
      for (QQuickItem* child : afterChildren) {
        if (!beforeChildren.contains(child) && qobject_cast<FlexItem*>(child)) {
          overlayCard = child;
          break;
        }
      }
      if (!overlayCard) {
        for (QQuickItem* child : afterChildren) {
          if (!beforeChildren.contains(child) && child->z() >= 910.0) {
            overlayCard = child;
            break;
          }
        }
      }
    }
    if (overlayCard) {
      auto onDismissed = [safeWin, &app, &decided]() {
        if (decided) return;
        if (safeWin && safeWin->hasOverlay()) return;
        decided = true;
        if (safeWin) safeWin->close();
        app.exit(1);
      };
      QObject::connect(overlayCard, &QQuickItem::enabledChanged, safeWin.data(),
                       onDismissed, Qt::QueuedConnection);
      QObject::connect(overlayCard, &QObject::destroyed, safeWin.data(),
                       onDismissed, Qt::QueuedConnection);
    }
  });

  return app.exec();
}
