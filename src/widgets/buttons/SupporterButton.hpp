// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#pragma once

#include <pajlada/signals/signalholder.hpp>

#include <functional>

namespace chatterino {

class PixmapButton;

/// ChattiFlexii: the golden arrow where Chatterino's update button stood -
/// it opens "Supporter werden". Not there for whoever is a supporter
/// already, nor without a login; an admin sees it anyway, to look at it.
/// @a relayout is called when it comes or goes.
void initSupporterButton(PixmapButton &button, std::function<void()> relayout,
                         pajlada::Signals::SignalHolder &signalHolder);

}  // namespace chatterino
