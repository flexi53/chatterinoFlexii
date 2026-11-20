// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "util/WhatsNew.hpp"

#include "Application.hpp"
#include "singletons/Settings.hpp"
#include "singletons/WindowManager.hpp"
#include "widgets/Window.hpp"

#include <QDialog>
#include <QDialogButtonBox>
#include <QLabel>
#include <QPushButton>
#include <QScrollArea>
#include <QString>
#include <QStringList>
#include <QVBoxLayout>

#include <array>

namespace {

struct Release {
    /// What is remembered as seen. It never changes once a release is out -
    /// the first ones were keyed by their English date, and changing a key
    /// would show everyone everything again.
    const char *id;
    /// Dated rather than numbered - the fork does not carry a version of its
    /// own, and a date says more about when something landed anyway.
    const char *date;
    std::initializer_list<const char *> changes;
};

/// Newest first. Add to the top when something lands that is worth telling
/// the user about; everything above what they last saw is shown at once.
const std::array<Release, 24> RELEASES{{
    {"20 November 2026",
     "20. November 2026",
     {
         "Bonus-Truhe: Bietet twitch.tv dir beim Zuschauen Bonus-Punkte an, "
         "wird der Kanalpunkte-Knopf neben der Eingabe golden und zeigt eine "
         "Truhe. Ein Klick holt sie ab, der nächste öffnet wieder die "
         "Belohnungen. Braucht die Anmeldung unter Twitch-Extras.",
         "Power-ups sehen aus wie auf twitch.tv: Ein „gigantisches“ Emote "
         "ist groß zu sehen, und eine Nachricht mit Effekt trägt dessen "
         "Farben.",
         "Drops-Knopf unten in der Eingabeleiste: Er steht nur da, solange "
         "der Kanal Drops vergibt, und öffnet deinen Fortschritt - golden, "
         "wenn einer fertig ist. Im Kanalmenü oben ist er dafür weg.",
         "Suche, Antwort-Verläufe, Chatterliste, Einstellungen, "
         "Mod-Assistent, Nuke und Notizen öffnen so groß und dort, wo du "
         "sie zuletzt hingezogen hast.",
         "ChattiFlexii braucht weniger Rechenleistung: Animierte Emotes und "
         "Paints zeichnen nur noch sich selbst neu statt große Teile des "
         "Chats.",
     }},
    {"29 October 2026",
     "27. bis 29. Oktober 2026",
     {
         "Mod-Statistik: /stats zeigt, wie viele Bans, Timeouts und "
         "gelöschte Nachrichten jeder Mod in diesem Kanal hatte - über einen "
         "Tag, eine Woche oder einen Monat, nach jeder Spalte sortierbar. "
         "Ein Doppelklick öffnet das Mod-Log dieser Person. Geht nur, wo du "
         "Mod bist.",
         "Mod-Alarme: Neben dem Grund stehen jetzt Vorlagen wie „Bitte "
         "nicht spammen“ oder „Bitte bleib respektvoll“ zum Anklicken. Die "
         "Liste änderst du unter Mod-Alarme → Allgemein.",
         "Die Bilder der Mod-Knöpfe liegen jetzt in ChattiFlexii selbst - "
         "OneDrive oder iCloud können sie nicht mehr wegnehmen.",
         "Der Tab „Neue Badges“ holt alles von hallofbadges.de, mit "
         "Anleitung zu jedem Badge, und braucht keinen Schlüssel mehr. "
         "Verbindest du unter Einstellungen → HallOfBadges dein Konto, "
         "zeigt er auch, was dir fehlt, dein Level und deine XP.",
         "Für Mods: Ein Banner sagt, wenn im Kanal gerade Werbung startet. "
         "Er und der AutoMod-Banner verschwinden nach 30 Sekunden von "
         "selbst, wie die anderen.",
         "Mod-Log und Mod-Statistik sind jetzt ein Fenster: oben die "
         "Zahlen je Mod, unten die Aktionen. Ein Klick auf einen Mod zeigt "
         "nur seine, ein Klick auf eine Zahl nur diese Art.",
     }},
    {"25 October 2026",
     "20. bis 25. Oktober 2026",
     {
         "Mod-Werkzeuge: /crossban und /crossunban für alle deine Kanäle, "
         "/modlogs, /raidsend, Lead-Mod und Editor vergeben, und ein Menü "
         "dafür in der Titelleiste. Die Entbannungsanträge zeigen links die "
         "Anträge und rechts die letzten Nachrichten der Person - auch "
         "gelöschte, damit du siehst, warum sie gebannt wurde.",
         "Die Usercard zeigt unter „Früher:“, wie jemand vorher hieß, lässt "
         "sich größer ziehen und merkt sich Größe und Platz.",
         "Was AutoMod zurückhält, liegt als Banner auf dem Chat. Wer "
         "vermutlich einen Bann umgeht, steht als „Verdächtig:“ in Rot oder "
         "Gelb da, mit Einschränken, Beobachten, Unbedenklich und Bannen "
         "direkt in der Zeile.",
         "Mod-Alarme: Ein Grund geht mit dem Timeout oder Bann mit, die "
         "Fenster zeigen den Kanal in seiner Farbe, und ein Satz auf der "
         "Wortliste wird auch anders formuliert gefunden.",
         "Für Streamer und Editoren: Doppelklick auf die Titelleiste ändert "
         "Titel und Kategorie, mit den früher benutzten Titeln zum "
         "Anklicken. Werbung startest, planst und verschiebst du in einem "
         "eigenen Fenster.",
         "GIFs aus Twitchs GIF-Auswahl erscheinen im Chat und lassen sich "
         "über den GIF-Knopf oder /gif schicken. Braucht die Anmeldung unter "
         "Twitch-Extras.",
         "In der Eingabezeile: deine Watch-Streak als Flamme - mit rotem "
         "Punkt, wenn du sie im Chat teilen kannst - und das Sub-Badge, das "
         "du im Kanal trägst. Clip- und GIF-Knopf sind nur da, wo du sie "
         "benutzen darfst.",
         "Unter dem Chat darf jetzt auch ein animiertes GIF, WebP oder ein "
         "Video liegen. Neues Theme „ChattiFlexii“ in den Farben des Logos.",
         "Chatti-Badge: Jeder gibt seinem Namen eine Farbe oder einen "
         "Verlauf, sichtbar in jedem ChattiFlexii. Der goldene Pfeil oben "
         "führt zu „Supporter werden“ - Supporter bekommen ein glänzendes, "
         "animiertes Gold.",
         "/bot schreibt mit Twitchs Bot-Badge. Dafür braucht es eine eigene "
         "Twitch-App, unter Twitch-Extras -> Bot-Badge.",
     }},
    {"18 October 2026",
     "8. bis 18. Oktober 2026",
     {
         "Twitch-Extras, eine neue Seite: Mit deiner Twitch-Anmeldung "
         "stimmst du ab, wettest und löst Kanalpunkte ein - auch die "
         "Belohnungen, die jeder Kanal hat: Nachricht hervorheben, im "
         "Sub-Only-Modus schreiben, Emote freischalten. Mods starten "
         "Umfragen und Vorhersagen. Deine Punkte stehen neben der Eingabe.",
         "Ein geplanter Raid erscheint als Banner - Mods schicken ihn sofort "
         "los oder brechen ihn ab. Jede Art von Banner schaltest du einzeln "
         "an und aus, und welche Ereignisse Symbol und Streifen bekommen "
         "ebenso.",
         "Usercard: Mods sehen, was Twitch von jemandem aufhebt, und die "
         "Notizen der anderen Mods. Als Streamer machst du jemanden von "
         "dort zum Editor.",
         "Chatti-Badge: Wer ChattiFlexii benutzt, trägt dessen Badge. Eigene "
         "Badges lädst du hoch, auch animiert - nach der Freigabe sieht "
         "sie jedes ChattiFlexii. Die Reihenfolge aller Badges stellst du "
         "unter Aussehen -> Chat ein.",
         "Die Alarme haben ihre eigene Seite, Mod-Alarme, mit den Kanälen, "
         "in denen sie laufen. Mod-Highlights kann die Mods aller Kanäle "
         "markieren, die whosthemod kennt.",
         "Ein Pin-Knopf neben den Moderationsknöpfen und /pin @user. Ein "
         "Split kann „Display only“ sein - ganz ohne Eingabezeile.",
         "Ein neues Logo: ein F aus Pinselstrichen.",
     }},
    {"4 October 2026",
     "28. September bis 4. Oktober 2026",
     {
         "Banner auf dem Chat: die angepinnte Nachricht in jedem Kanal, "
         "Umfragen und Vorhersagen mit einem Balken für die Zeit, die noch "
         "bleibt, und der Hype-Train mit seinem Level.",
         "Ein Bild deiner Wahl unter dem Chat, für jeden Chat eigens - unter "
         "Aussehen -> Chat.",
         "Ein Bereich unten im Fenster, der beim Tab-Wechsel bleibt - etwa "
         "für die Erwähnungen. „Keep at the bottom“ im Menü eines Splits "
         "schickt ihn dorthin.",
         "Mit Alt beim Ziehen einer Grenze bleibt Platz zwischen zwei Chats "
         "frei. Die Titelleiste nutzt zwei Zeilen, mit der Kurve darüber.",
         "Emotes werden auch ohne Doppelpunkt vorgeschlagen, und Enter "
         "schickt die Nachricht ab, egal welche Auswahl gerade offen ist.",
         "Die Einstellungsseiten stehen in Gruppen, die von ChattiFlexii "
         "zuerst.",
     }},
    {"27 September 2026",
     "20. bis 27. September 2026",
     {
         "Mod-Alarme: ein Alarm für Wörter auf deiner Liste, mit eigenen "
         "Stufen je Wort. Ein Bann kann eine Stufe sein, aus dem Alarm "
         "heraus verwarnst du, und der Emote-Alarm löscht so viele "
         "Nachrichten, wie du sagst. Die Glocke in der Eingabezeile schaltet "
         "die Alarme für einen Kanal stumm.",
         "Moderation: /nuke <Satz> sammelt alle, die ihn geschrieben haben, "
         "in einem Fenster mit einem Timeout-Knopf für alle. AutoMods "
         "gesperrte Wörter mit /blockterm, /unblockterm und /blockterms. "
         "Ein Timeout gilt für die ganze Shared-Chat-Runde.",
         "/hide <Name> blendet jemanden nur für dich aus, /unhide holt ihn "
         "zurück. Tippst du /, werden die Befehle vorgeschlagen.",
         "Titelleiste, eine eigene Seite: Teile per Ziehen anordnen, und die "
         "Kurve zeigt beim Drüberfahren, wie ein Abschnitt des Streams war - "
         "Nachrichten, Zuschauer und was passiert ist. Ein Knopf öffnet den "
         "Kanal auf TwitchTracker.",
         "Badges: ein Fenster wie die Chat-Identität auf twitch.tv, um aus "
         "der Eingabezeile zu wählen, welches Badge du trägst. HallOfBadges "
         "meldet im Tab „Neue Badges“, wenn ein neues zu haben ist.",
         "Mod-Highlights hat den Tab „Mod-Änderungen“: wer in deinen "
         "Kanälen Mod geworden ist und wer nicht mehr.",
         "Notizen, eine eigene Seite: alles, was du über Leute notiert hast, "
         "mit einem Stift vor ihrem Namen im Chat. „Merken“ im Rechtsklick "
         "legt eine Nachricht in den Tab „Gemerkt“. Ein Clip-Knopf in der "
         "Eingabezeile clippt mit einem Klick.",
         "Usercard: verwarnen wie auf twitch.tv, und ihr Chat und ihre "
         "7TV-Seite einen Klick entfernt.",
         "Der Tab folgt dem Streamer, den du im Browser schaust - mit der "
         "Chatterino-Browsererweiterung und der Kette in der Eingabezeile.",
         "Aussehen: zwei neue Looks, Compact und Flat, zehn Logos zur Wahl "
         "und ein Rand um den Tab, auf dem du bist. Stumme Kanäle sieht man "
         "am Tab, und eine Nachricht, die dich beim Namen nennt, blinkt "
         "dreimal.",
     }},
    {"19 September 2026 (11)",
     "19. September 2026 - Nachtrag 10",
     {
         "Aussehen -> Chat: auf Wunsch ein kleines Profilbild vor jedem Namen im "
         "Chat. Aussehen -> Tabs: ein roter Rand um den Split, in den du tippst.",
         "Ansichten: Unter Sichern & Übertragen speicherst du alle Einstellungen "
         "unter einem Namen - etwa „Moderieren“ und „Entspannt“ - und wechselst "
         "mit einem Klick, auch per Rechtsklick auf die Tab-Leiste. Was du "
         "vorher hattest, bleibt als „Vor dem Wechsel“ erhalten.",
     }},
    {"19 September 2026 (10)",
     "19. September 2026 - Nachtrag 9",
     {
         "Updates mit einem Klick: „Jetzt aktualisieren“ lädt die neue "
         "Version, prüft sie, tauscht ChattiFlexii aus und startet es neu - "
         "ohne DMG, ohne Programme-Ordner und ohne Rechtsklick -> Öffnen. "
         "Deine Einstellungen bleiben. Ab dem nächsten Update, auf dem Mac.",
     }},
    {"19 September 2026 (9)",
     "19. September 2026 - Nachtrag 8",
     {
         "Aussehen -> Tabs: ein roter Live-Ring ums Profilbild statt des "
         "Punkts, und im Split-Kopf auf Wunsch das Bild des Kanals, das "
         "Cover dessen, was er streamt, und eine kleine Kurve, wie viel im "
         "Chat los ist.",
         "Aussehen -> Chat: Subs ⭐, Gifts 🎁, Raids 🚀, Ankündigungen 📣, "
         "Timeouts ⏱️, Banns 🔨 und mehr bekommen ein Symbol und eine Farbe, "
         "und Nachrichten, die dich erwähnen, leuchten kurz auf.",
         "Alles ist am Anfang aus - jeder Bereich hat seinen "
         "„Standard“-Knopf.",
     }},
    {"19 September 2026 (8)",
     "19. September 2026 - Nachtrag 7",
     {
         "Der Fokus-Knopf wirkt nur noch auf das Fenster, in dem du ihn "
         "drückst - dein zweites Fenster bleibt, wie es ist. Jedes Fenster "
         "merkt sich das für sich.",
         "Neuer Knopf unten in der Eingabezeile (Mülleimer): leert den Chat "
         "dieses Splits, nur bei dir - wie „Clear messages“, etwa für "
         "erledigte Mentions.",
         "Tabs mit Profilbild sind jetzt genau so breit wie Bild, Name und "
         "das X - kein leerer Platz mehr, und der Name wird beim X nicht mehr "
         "abgeschnitten.",
     }},
    {"19 September 2026 (7)",
     "19. September 2026 - Nachtrag 6",
     {
         "Profilbilder - in den Tabs, bei Mods im Chat und in den "
         "Alarmfenstern - laden schneller und zuverlässig: Namen werden "
         "gesammelt nachgeschlagen, was Twitch geantwortet hat, bleibt "
         "gespeichert, sodass die Bilder nach einem Neustart sofort da sind, "
         "und ein Bild, das beim Start noch nicht kam, wird nachgeholt, "
         "statt ganz zu fehlen.",
         "7TV-Badges werden geladen, sobald 7TV sie meldet, nicht erst wenn "
         "sie zum ersten Mal gezeigt werden - sie sind also schneller da.",
     }},
    {"19 September 2026 (6)",
     "19. September 2026 - Nachtrag 5",
     {
         "Die Rollen-Streifen nehmen jetzt von selbst die Farben deiner "
         "Badge-Highlights (Highlights -> Badges). Wo eine Rolle so eine "
         "Farbe hat, ist das Feld unter Aussehen -> Chat ausgegraut; für die "
         "übrigen stellst du die Farbe dort ein.",
         "Neue Nachrichten blenden weicher ein und gleiten an ihren Platz. "
         "Dazu passt „Chat weich nachrutschen lassen“ unter Aussehen -> Chat, "
         "damit der Chat nicht um eine Zeile springt.",
     }},
    {"19 September 2026 (5)",
     "19. September 2026 - Nachtrag 4",
     {
         "Die Fokus-Ansicht hat jetzt einen eigenen Knopf unten in der "
         "Eingabezeile, neben dem Emote-Knopf (vier Ecken): ein "
         "Klick blendet Tabs, Knöpfe und Split-Köpfe aus, noch einer holt sie "
         "zurück. Tab-Gruppen mit „Always Show Group“ bleiben dabei stehen.",
         "Mit „Nur Live-Tabs“ erreichen die Tastenkürzel zum Tab-Wechsel jetzt "
         "auch die Tabs von Gruppen mit „Always Show Group“, wenn der Kanal "
         "offline ist.",
     }},
    {"19 September 2026 (4)",
     "19. September 2026 - Nachtrag 3",
     {
         "Einstellungen -> Aussehen hat jetzt Reiter - Stil, Tabs, Chat und "
         "Farben - und neue Möglichkeiten. Alles ist am Anfang aus, und jeder "
         "Bereich hat einen „Standard“-Knopf, der ihn zurücksetzt.",
         "Chat: mehr Abstand zwischen Nachrichten, die Nachricht unter der "
         "Maus hervorheben, neue Nachrichten sanft einblenden und "
         "Rollen-Streifen - ein farbiger Streifen links zeigt Streamer, Mods, "
         "VIPs und auf Wunsch Subs.",
         "Tabs: das Profilbild des Kanals vor dem Tab-Namen.",
         "Fokus-Ansicht: blendet Tab-Leiste und Split-Köpfe aus, nur die Chats "
         "bleiben. „Fokus beenden“ oben rechts holt alles zurück.",
         "Farben: ein eigenes Farbschema über dem Theme - Hintergrund, Text, "
         "Links, Akzent, Split-Kopf und Eingabefeld.",
     }},
    {"19 September 2026 (3)",
     "19. September 2026 - Nachtrag 2",
     {
         "Beim Abgleich bleiben deine Fenster, wo sie sind: Übernimmst du die "
         "Einstellungen vom anderen Computer, kommen Einstellungen und Tabs "
         "mit, aber Hauptfenster, Popups und Alarmfenster behalten Platz und "
         "Größe auf diesem Bildschirm.",
     }},
    {"19 September 2026 (2)",
     "19. September 2026 - Nachtrag",
     {
         "ChattiFlexii sagt dir jetzt selbst, wenn es eine neue Version gibt, "
         "und lädt sie auf Wunsch herunter - ab dieser Version, in den "
         "Downloads von GitHub. Einstellungen -> About hat einen Knopf zum "
         "Suchen.",
         "Abgleich zwischen deinen Computern: Unter Sichern & Übertragen -> "
         "Abgleich einschalten, auf beiden. Jeder legt seine Einstellungen "
         "über iCloud Drive ab, und der andere fragt beim Start, ob er die "
         "neueren übernehmen soll. Der Twitch-Login bleibt auf jedem "
         "Computer.",
     }},
    {"19 September 2026",
     "19. September 2026",
     {
         "Highlights mit Schreibweisen: Unter Einstellungen -> Highlights -> "
         "Messages macht \"Mit Schreibweisen...\" aus einem Wort ein "
         "Highlight, das es auch abgewandelt findet - f0ll0w3r, "
         "f.o.l.l.o.w.e.r, fooollower, mit kyrillischen Buchstaben oder "
         "daemlich statt dämlich. Vorher kannst du es an einer Nachricht "
         "ausprobieren.",
     }},
    {"18 September 2026 (5)",
     "18. September 2026 - Nachtrag 4",
     {
         "Der Chat liest sich leichter: Unter Einstellungen -> Aussehen -> "
         "Lesbarkeit stellst du ein, wie deutlich sich jede zweite Nachricht "
         "abhebt - von dezent bis stark, neutral oder in einer eigenen Farbe.",
         "Auf Wunsch wechselt der Hintergrund nur, wenn jemand anderes "
         "schreibt. Mehrere Nachrichten desselben Users hintereinander lesen "
         "sich dann wie ein Block.",
     }},
    {"18 September 2026 (4)",
     "18. September 2026 - Nachtrag 3",
     {
         "Auch der Emote-Spam-Alarm geht eine Stufe höher, wenn niemand "
         "eingreift: Flutet jemand nach einem ignorierten Alarm weiter, kommt "
         "er mit der nächsten Stufe wieder.",
         "Im Alarm-Fenster gibt es jetzt für jede Aktion einen Knopf - Löschen "
         "und alle Timeout-Dauern. Die empfohlene leuchtet in der Farbe des "
         "Reasons; für Sonderfälle wählst du einfach eine andere.",
     }},
    {"18 September 2026 (3)",
     "18. September 2026 - Nachtrag 2",
     {
         "Der Alarm für wiederholte Nachrichten geht auch dann eine Stufe "
         "höher, wenn niemand eingreift: Schickt jemand die Nachricht nach dem "
         "ersten Alarm dreimal weiter, kommt er mit der nächsten Stufe wieder - "
         "statt immer wieder mit 30 Sekunden.",
     }},
    {"18 September 2026 (2)",
     "18. September 2026 - Nachtrag",
     {
         "Jede Art von Mod-Alarm hat ihren eigenen Ton, damit du ihn nicht mit "
         "dem Live-Ping verwechselst - fünf neue Töne sind dabei, oder eine "
         "eigene Datei. Einstellbar unter Mod-Alarme, im Reiter der "
         "jeweiligen Alarm-Art.",
         "Die automatische Sicherung läuft jeden Tag, alle 3 Tage, jede Woche "
         "oder alle 2 Wochen, und es gibt immer nur eine Sicherung, die jedes "
         "Mal ersetzt wird.",
     }},
    {"18 September 2026",
     "18. September 2026",
     {
         "Die Mod-Alarme zeigen den Grund als leuchtende REASON-Box, in einer "
         "eigenen, einstellbaren Farbe je Alarm-Art. Ihre Einstellungen sind "
         "in Reiter aufgeteilt.",
         "Alarm-Fenster lassen sich größer ziehen und verschieben - Größe und "
         "Ort werden gemerkt.",
         "Captions können Profilbilder zeigen: Ein @name in einer Caption wird "
         "zum runden Profilbild dieses Kanals.",
         "Mod-Highlights: Kanäle auswählen, und deren Mods bekommen im Chat die "
         "Profilbilder dieser Kanäle - Bots ausgenommen. Braucht das Plugin "
         "WhoseTheMod.",
         "Die Usercard zeigt, in welchen Kanälen jemand Mod ist.",
         "Sichern & Übertragen: Dein komplettes ChattiFlexii in einen Ordner packen "
         "und auf einem anderen Gerät genau so übernehmen - auch gleich beim "
         "ersten Start. Dazu automatische Sicherungen, auf Wunsch in iCloud "
         "Drive.",
         "Nachrichten anpinnen: /pin und /unpin, und „Pin“ im Moderate-Menü "
         "einer Nachricht.",
         "Alle Fenster, die ChattiFlexii mitbringt, sind jetzt auf Deutsch.",
         "Behoben: der Absturz beim Ändern einer benannten Farbe, und der "
         "Antwort-Knopf sitzt bei Nachrichten mit Caption wieder direkt hinter "
         "dem Text.",
     }},
    {"13 September 2026",
     "13. September 2026",
     {
         "Farben für die Tab-Leiste und die Tabs auf der Seite Aussehen - "
         "Hintergrund, ausgewählter Tab und Farbverlauf, in beiden Looks.",
         "Benenne im Farbwähler die Farben, die du immer wieder nimmst - dann "
         "bekommt mit einem Klick auf „Mods“ jeder Mod dieselbe Farbe.",
         "Ein Alarm für User, die dieselbe - oder fast dieselbe - Nachricht "
         "dreimal hintereinander schicken, mit ihren Nachrichten, den Timeouts "
         "dazwischen und einem Timeout-Knopf, der jedes Mal eine Stufe höher "
         "geht (anfangs 30s, 1m, 5m, 10m, 30m, einstellbar). Pro Kanal unter "
         "Mod-Alarme einzuschalten.",
         "Ein Alarm für Emote-Spam - die Emotes werden über kurze Zeit "
         "zusammengezählt, sodass auch kurze Schwälle zählen: anfangs löschen, "
         "löschen, dann 30 Sekunden Timeout, genauso einstellbar.",
         "Etwas mehr Abstand zwischen den Tab-Reihen.",
     }},
    {"8 September 2026",
     "8. September 2026",
     {
         "Tab-Gruppen: Tabs unter einer benannten Überschrift sammeln, "
         "einklappen, eine ganze Gruppe auf einmal einfärben, per Ziehen "
         "verschieben und so festhalten, dass sie auch bei „nur Live-Tabs“ "
         "sichtbar bleibt.",
         "Eine Caption-Spalte auf allen Highlight-Seiten. Was du dort "
         "einträgst, steht neben passenden Nachrichten am Ende der letzten "
         "Zeile.",
         "Das Label für erste Nachrichten ist jetzt eine Caption wie jede "
         "andere - es steht in der Zeile First Messages und ist anfangs "
         "FIRST.",
         "Eine Look-Seite in den Einstellungen, mit dem klassischen Look und "
         "einem modernen, der alles etwas abrundet.",
         "Die Usercard zeigt sieben Tage Nachrichten eines Users statt etwa "
         "einer Stunde.",
         "Chatterino-Homies-Badges, und 7TV-Badges, die beim Betreten eines "
         "Kanals laden statt erst, wenn der User schreibt.",
         "Die gemeinsame Zuschauerzahl eines Stream Together im Split-Header.",
         "Chat-Logs älter als vierzehn Tage werden beim Start aufgeräumt.",
         "crossbanned und WhoseTheMod sind dabei. WhoseTheMod läuft ab dem "
         "ersten Start, crossbanned schaltest du unter Einstellungen → "
         "Plugins ein.",
     }},
}};

QString buildBody(const QStringList &ids)
{
    QString html;

    for (const auto &release : RELEASES)
    {
        if (!ids.contains(QString::fromUtf8(release.id)))
        {
            continue;
        }

        html += QStringLiteral("<h3 style='margin-bottom:4px'>%1</h3><ul>")
                    .arg(QString::fromUtf8(release.date).toHtmlEscaped());

        for (const auto *change : release.changes)
        {
            html += QStringLiteral("<li style='margin-bottom:6px'>%1</li>")
                        .arg(QString::fromUtf8(change).toHtmlEscaped());
        }

        html += QStringLiteral("</ul>");
    }

    return html;
}

}  // namespace

namespace chatterino {

void showWhatsNew()
{
    const auto newest = QString::fromUtf8(RELEASES.front().id);
    const auto lastSeen = getSettings()->lastSeenChanges.getValue();

    if (lastSeen == newest)
    {
        return;
    }

    // Everything down to what they last saw. An unknown value - a fresh
    // profile, or a downgrade - means they have seen none of it.
    QStringList unseen;
    for (const auto &release : RELEASES)
    {
        const auto id = QString::fromUtf8(release.id);
        if (id == lastSeen)
        {
            break;
        }

        unseen.append(id);
    }

    if (unseen.isEmpty())
    {
        return;
    }

    auto *parent = static_cast<QWidget *>(
        &getApp()->getWindows()->getMainWindow());

    auto *dialog = new QDialog(parent);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(QStringLiteral("Neu in ChattiFlexii"));
    dialog->setMinimumSize(480, 440);

    auto *layout = new QVBoxLayout(dialog);

    auto *body = new QLabel(buildBody(unseen), dialog);
    body->setTextFormat(Qt::RichText);
    body->setWordWrap(true);
    body->setAlignment(Qt::AlignTop);
    body->setContentsMargins(4, 0, 12, 0);

    auto *scroll = new QScrollArea(dialog);
    scroll->setWidget(body);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    layout->addWidget(scroll, 1);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok, dialog);
    buttons->button(QDialogButtonBox::Ok)->setText(QStringLiteral("Alles klar"));
    QObject::connect(buttons, &QDialogButtonBox::accepted, dialog,
                     &QDialog::close);
    layout->addWidget(buttons);

    getSettings()->lastSeenChanges.setValue(newest);

    dialog->show();
}

}  // namespace chatterino
