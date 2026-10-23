// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#pragma once

#include <QString>

#include <functional>
#include <memory>

namespace chatterino {

class TwitchChannel;

}  // namespace chatterino

/// ChattiFlexii: messages with Twitch's bot badge - /bot. Twitch gives the
/// badge to messages sent through its API with an app's own token, from an
/// account that allowed that app to chat as a bot. That needs an app of
/// one's own on dev.twitch.tv: its Client-ID and secret go under
/// Twitch-Extras, the secret into the keychain.
namespace chatterino::botbadge {

/// Whether the Client-ID and the secret are there
bool ready();

/// Reads the secret from the keychain, once; @a then runs when it is there
void load(std::function<void()> then = {});
void setSecret(const QString &secret);
bool hasSecret();

/// Where the chat account allows the app to chat as a bot - opened in the
/// browser once
QString allowUrl();

/// Sends @a message to @a channel with the bot badge; what goes wrong is
/// said in the channel
void send(const std::shared_ptr<TwitchChannel> &channel,
          const QString &message);

}  // namespace chatterino::botbadge
