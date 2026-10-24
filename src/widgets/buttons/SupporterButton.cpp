// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "widgets/buttons/SupporterButton.hpp"

#include "Application.hpp"
#include "controllers/accounts/AccountController.hpp"
#include "providers/chattibadges/ChattiBadges.hpp"
#include "providers/twitch/TwitchAccount.hpp"
#include "widgets/buttons/PixmapButton.hpp"
#include "widgets/dialogs/SupporterWindow.hpp"

#include <QImage>
#include <QPixmap>
#include <QPointer>

namespace chatterino {

namespace {

/// Chatterino's update arrow, turned to point up and in gold
QPixmap goldenArrow()
{
    QImage arrow = QImage(QStringLiteral(":/buttons/update.png"))
                       .convertToFormat(QImage::Format_ARGB32)
                       .mirrored(false, true);
    const QColor gold(0xf5, 0xc5, 0x42);
    for (int y = 0; y < arrow.height(); ++y)
    {
        auto *line = reinterpret_cast<QRgb *>(arrow.scanLine(y));
        for (int x = 0; x < arrow.width(); ++x)
        {
            line[x] = qRgba(gold.red(), gold.green(), gold.blue(),
                            qAlpha(line[x]));
        }
    }
    return QPixmap::fromImage(arrow);
}

}  // namespace

void initSupporterButton(PixmapButton &button, std::function<void()> relayout,
                         pajlada::Signals::SignalHolder &signalHolder)
{
    button.setPixmap(goldenArrow());
    button.setToolTip(QStringLiteral("Supporter werden - das goldene F"));
    button.hide();

    QObject::connect(&button, &Button::leftClicked, &button, [&button] {
        auto *window = new SupporterWindow(button.window());
        window->showNear(button.window());
    });

    // Whether to show it: asked of the badge server for the account in use
    const auto refresh = [&button, relayout] {
        QPointer<PixmapButton> guard(&button);
        if (getApp()->getAccounts()->twitch.getCurrent()->isAnon())
        {
            button.hide();
            relayout();
            return;
        }
        chattibadges::me(
            &button,
            [guard, relayout](const chattibadges::Me &me) {
                if (!guard)
                {
                    return;
                }
                guard->setVisible(!me.supporter || me.isAdmin);
                relayout();
            },
            [guard, relayout](const QString &) {
                if (guard)
                {
                    guard->hide();
                    relayout();
                }
            });
    };
    refresh();
    // Asked again for another account - and let go of with the button
    auto connection =
        getApp()->getAccounts()->twitch.currentUserChanged.connect([refresh] {
            refresh();
        });
    QObject::connect(&button, &QObject::destroyed, [connection]() mutable {
        connection.disconnect();
    });
    std::ignore = signalHolder;
}

}  // namespace chatterino
