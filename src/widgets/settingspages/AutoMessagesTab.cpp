// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "widgets/settingspages/AutoMessagesTab.hpp"

#include "singletons/Settings.hpp"
#include "widgets/settingspages/PageSections.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QTimer>
#include <QVBoxLayout>

namespace chatterino {

using namespace pagesections;

namespace {

using Kind = AutoMessages::Kind;

/// Seconds with a decimal place, which take a point as well as a comma: in
/// German the point parts thousands, so "2.5" came out as 25
class SecondsSpinBox : public QDoubleSpinBox
{
public:
    SecondsSpinBox()
    {
        this->setDecimals(1);
        this->setSingleStep(0.5);
        this->setSuffix(" s");
    }

    QValidator::State validate(QString &text, int &pos) const override
    {
        text = this->withDecimalPoint(text);
        return QDoubleSpinBox::validate(text, pos);
    }

    double valueFromText(const QString &text) const override
    {
        return QDoubleSpinBox::valueFromText(this->withDecimalPoint(text));
    }

private:
    QString withDecimalPoint(QString text) const
    {
        const auto point = this->locale().decimalPoint();
        if (point != u".")
        {
            text.replace(u'.', point);
        }
        return text;
    }
};

const std::vector<Kind> KINDS{Kind::Gift, Kind::Sub,  Kind::Resub,
                              Kind::Raid, Kind::Chat, Kind::Ad};

/// One line in the list: on or off, what, where, the first answer
QString titleOf(const AutoMessages::Rule &rule)
{
    QString what = AutoMessages::nameOf(rule.kind);
    if (rule.kind == Kind::Gift)
    {
        what = QStringLiteral("Ab %1 Gift%2")
                   .arg(rule.minCount)
                   .arg(rule.minCount == 1 ? "" : "s");
    }
    else if (rule.kind == Kind::Raid)
    {
        what = QStringLiteral("Raid ab %1").arg(rule.minCount);
    }
    else if (rule.kind == Kind::Chat)
    {
        // The words where there are some - a regex reads badly in a list
        what = QStringLiteral("Chat: %1")
                   .arg(rule.text.trimmed().isEmpty() ? rule.pattern
                                                      : rule.text.trimmed());
    }
    const auto where =
        rule.channel.isEmpty() ? QStringLiteral("alle Kanäle") : rule.channel;
    auto first = rule.replies.isEmpty() ? QStringLiteral("(keine Antwort)")
                                        : rule.replies.first();
    if (rule.repeat > 1)
    {
        first += QStringLiteral(" (%1×)").arg(rule.repeat);
    }
    return QStringLiteral("%1 · %2 → %3").arg(what, where, first);
}

}  // namespace

AutoMessagesTab::AutoMessagesTab()
{
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    auto &s = *getSettings();

    addText(layout,
            "Dein Account antwortet von selbst im Chat, wenn etwas passiert: "
            "Subs, Resubs, Sub-Gifts ab einer Anzahl, Raids, oder eine "
            "Chat-Nachricht passt auf ein Muster (Regex, wie bei Fossabot).");
    addText(layout,
            "Platzhalter in der Antwort: {user} oder einfach username = wer "
            "es war (bei Chat: wer geschrieben hat), {anzahl} = "
            "Anzahl Gifts bzw. Raider, {monate} = Sub-Monate, {kanal} = Kanal. "
            "Beispiel: Kussdigga {anzahl}",
            true);
    addText(layout,
            "Es zählt nur, was live hereinkommt - nie der Verlauf beim "
            "Betreten eines Kanals, nie deine eigenen Nachrichten, Subs oder "
            "Gifts. Ein Gift von 10 Subs ist ein Ereignis, nicht zehn. In "
            "einem Kanal gehen höchstens alle 2 Sekunden eine Antwort raus.",
            true);

    addHeading(layout, "An und aus");
    addText(layout,
            "Pro Kanal mit der Sprechblase im Eingabefeld: grün = an, "
            "durchgestrichen = aus. Ohne sie antwortet nirgends etwas, "
            "egal welche Regeln hier stehen.",
            true);
    this->onStatus_ = addText(layout, QString());
    const auto showOn = [this] {
        const auto channels = AutoMessages::onChannels();
        this->onStatus_->setText(
            channels.isEmpty()
                ? QStringLiteral("Gerade in keinem Kanal an.")
                : QStringLiteral("An in: %1").arg(channels.join(", ")));
    };
    showOn();
    s.autoMessagesChannels.connect(
        [showOn](const QString &, auto) {
            showOn();
        },
        this->connections_, false);
    {
        auto *allOff = new QPushButton("Überall aus");
        QObject::connect(allOff, &QPushButton::clicked, [] {
            getSettings()->autoMessagesChannels = QString();
        });
        addButtonRow(layout, allOff);
    }

    addHeading(layout, "Regeln");
    addText(layout,
            "Bei Gifts und Raids antwortet von mehreren passenden Regeln die "
            "mit der höchsten Schwelle - lege also z. B. ab 1, ab 10 und ab 50 "
            "an. Sonst antwortet die erste passende in der Liste.",
            true);
    this->list_ = new QListWidget;
    this->list_->setMinimumHeight(140);
    layout->addWidget(this->list_);
    {
        auto *row = new QWidget;
        auto *buttons = new QHBoxLayout(row);
        buttons->setContentsMargins(0, 0, 0, 0);
        auto *add = new QPushButton("Neue Regel");
        this->remove_ = new QPushButton("Löschen");
        this->up_ = new QPushButton("Hoch");
        this->down_ = new QPushButton("Runter");
        for (auto *b : {add, this->remove_, this->up_, this->down_})
        {
            buttons->addWidget(b);
        }
        buttons->addStretch(1);
        layout->addWidget(row);

        QObject::connect(add, &QPushButton::clicked, this, [this] {
            AutoMessages::Rule rule;
            rule.replies = {QStringLiteral("Kussdigga {anzahl}")};
            this->rules_.push_back(rule);
            this->current_ = static_cast<int>(this->rules_.size()) - 1;
            this->save();
            this->showList();
        });
        QObject::connect(this->remove_, &QPushButton::clicked, this, [this] {
            if (this->current_ < 0)
            {
                return;
            }
            this->rules_.erase(this->rules_.begin() + this->current_);
            this->current_ = std::min(
                this->current_, static_cast<int>(this->rules_.size()) - 1);
            this->save();
            this->showList();
        });
        const auto move = [this](int by) {
            const auto to = this->current_ + by;
            if (this->current_ < 0 || to < 0 ||
                to >= static_cast<int>(this->rules_.size()))
            {
                return;
            }
            std::swap(this->rules_[this->current_], this->rules_[to]);
            this->current_ = to;
            this->save();
            this->showList();
        };
        QObject::connect(this->up_, &QPushButton::clicked, this, [move] {
            move(-1);
        });
        QObject::connect(this->down_, &QPushButton::clicked, this, [move] {
            move(1);
        });
    }
    QObject::connect(this->list_, &QListWidget::currentRowChanged, this,
                     [this](int row) {
                         if (this->filling_)
                         {
                             return;
                         }
                         this->current_ = row;
                         this->showRule();
                     });
    QObject::connect(this->list_, &QListWidget::itemChanged, this,
                     [this](QListWidgetItem *item) {
                         const auto row = this->list_->row(item);
                         if (this->filling_ || row < 0 ||
                             row >= static_cast<int>(this->rules_.size()))
                         {
                             return;
                         }
                         this->rules_[row].enabled =
                             item->checkState() == Qt::Checked;
                         if (row == this->current_)
                         {
                             const QSignalBlocker b(this->ruleOn_);
                             this->ruleOn_->setChecked(
                                 this->rules_[row].enabled);
                         }
                         this->save();
                     });

    // The chosen rule
    this->editor_ = new QWidget;
    auto *editor = new QVBoxLayout(this->editor_);
    editor->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(this->editor_);
    addHeading(editor, "Regel bearbeiten");

    auto *form = new QFormLayout;
    editor->addLayout(form);

    this->ruleOn_ = new QCheckBox("Regel ist an");
    form->addRow(this->ruleOn_);

    this->kind_ = new QComboBox;
    for (auto kind : KINDS)
    {
        this->kind_->addItem(AutoMessages::nameOf(kind),
                             static_cast<int>(kind));
    }
    form->addRow("Wenn", this->kind_);

    this->channel_ = new QLineEdit;
    this->channel_->setPlaceholderText("leer = alle Kanäle, z. B. zarbex");
    form->addRow("Kanal", this->channel_);

    {
        this->patternRow_ = new QWidget;
        auto *box = new QVBoxLayout(this->patternRow_);
        box->setContentsMargins(0, 0, 0, 0);
        this->patternMode_ = new QComboBox;
        this->patternMode_->addItem("Wörter - einfach hinschreiben");
        this->patternMode_->addItem("Regex - für Fortgeschrittene");
        box->addWidget(this->patternMode_);

        this->simpleBox_ = new QWidget;
        auto *simple = new QVBoxLayout(this->simpleBox_);
        simple->setContentsMargins(0, 0, 0, 0);
        this->fromText_ = new QLineEdit;
        this->fromText_->setPlaceholderText(
            "z. B. wie lange streamst du heute");
        this->fromText_->setToolTip(
            "Ein Satz, auf den geantwortet werden soll - mit „ähnlich\n"
            "gestellte Fragen“ findet er auch die Frage anders formuliert.\n"
            "Groß-/Kleinschreibung und Satzzeichen sind egal.\n"
            "\n"
            ",  trennt Alternativen: wann stream, wann live\n"
            "&  alle Teile, egal in welcher Reihenfolge: wann & stream\n"
            "*  am Wortende: bau* findet bau, baust, baut, bauen");
        simple->addWidget(this->fromText_);
        auto *help = new QLabel(
            "<small>Satzzeichen egal · <b>,</b> oder · <b>&amp;</b> alle, "
            "Reihenfolge egal · <b>*</b> beliebiges Wortende</small>");
        help->setTextFormat(Qt::RichText);
        simple->addWidget(help);
        this->variants_ =
            new QCheckBox("Auch anders geschrieben finden (w4nn, waaann)");
        this->variants_->setToolTip(
            "Wie bei den Highlights: Zahlen und Zeichen statt Buchstaben,\n"
            "gedehnte Buchstaben und gleich aussehende aus anderen Alphabeten.");
        simple->addWidget(this->variants_);
        this->similar_ = new QCheckBox(
            "Auch ähnlich gestellte Fragen erkennen (empfohlen)");
        this->similar_->setToolTip(
            "Aus dem Satz zählen die Wörter, die etwas sagen - ohne „du“,\n"
            "„ist“, „noch“ und Co. -, gekürzt auf ihren Stamm. Eine Nachricht\n"
            "passt, wenn die meisten davon vorkommen, in beliebiger\n"
            "Reihenfolge. „wie lange streamst du heute“ findet so auch\n"
            "„wie lange heute noch?“ und „wie lang bist du heute am start“.\n"
            "Teile mit & oder * gelten genau so, wie sie geschrieben sind.");
        simple->addWidget(this->similar_);
        box->addWidget(this->simpleBox_);

        this->pattern_ = new QLineEdit;
        this->pattern_->setPlaceholderText(R"(\bwann\s+stream\b)");
        this->pattern_->setToolTip(
            "Regulärer Ausdruck, Groß-/Kleinschreibung egal. Beispiele:\n"
            "\\bhallo\\b - das Wort hallo\n"
            "^!discord$ - genau !discord\n"
            "(wann|when).*(stream|live) - beides in einem Satz");
        box->addWidget(this->pattern_);
        this->patternStatus_ = new QLabel;
        this->patternStatus_->setWordWrap(true);
        this->patternStatus_->setTextFormat(Qt::RichText);
        box->addWidget(this->patternStatus_);
        this->remember_ =
            new QCheckBox("Aufs Gespräch achten (empfohlen)");
        this->remember_->setToolTip(
            "Der Bot merkt sich die letzten Minuten im Chat. Er schweigt,\n"
            "wenn jemand anderes schon geantwortet hat, während er wartet,\n"
            "wenn die Nachricht an eine andere Person gerichtet ist, und\n"
            "wenn dieselbe Person diese Antwort vor unter 10 Minuten bekam.\n"
            "Dieselbe Antwort kommt auch nicht zweimal hintereinander.");
        box->addWidget(this->remember_);
        form->addRow("Erkennen", this->patternRow_);
    }
    {
        this->count_ = new QSpinBox;
        this->count_->setRange(1, 100000);
        this->countRow_ = this->count_;
        this->countLabel_ = new QLabel("Ab Anzahl");
        form->addRow(this->countLabel_, this->count_);
    }

    this->replies_ = new QPlainTextEdit;
    this->replies_->setPlaceholderText(
        "Kussdigga {anzahl}\nDanke {user} für {anzahl} Subs!\n"
        "@username ich baue gerade ein Haus");
    this->replies_->setToolTip(
        "Eine Antwort pro Zeile - jedes Mal wird zufällig eine davon "
        "genommen.");
    this->replies_->setFixedHeight(
        this->replies_->fontMetrics().lineSpacing() * 5 + 16);
    form->addRow("Antworten\n(eine pro Zeile,\nzufällig)", this->replies_);

    {
        auto *row = new QWidget;
        auto *box = new QHBoxLayout(row);
        box->setContentsMargins(0, 0, 0, 0);
        this->delayMin_ = new SecondsSpinBox;
        this->delayMax_ = new SecondsSpinBox;
        for (auto *spin : {this->delayMin_, this->delayMax_})
        {
            spin->setRange(0, 600);
        }
        box->addWidget(new QLabel("zufällig zwischen"));
        box->addWidget(this->delayMin_);
        box->addWidget(new QLabel("und"));
        box->addWidget(this->delayMax_);
        box->addStretch(1);
        row->setToolTip("So lange wartet er vor dem Senden - jedes Mal neu "
                        "gewürfelt, damit es nicht nach Bot aussieht.");
        form->addRow("Verzögerung", row);
    }

    this->cooldown_ = new QSpinBox;
    this->cooldown_->setRange(0, 86400);
    this->cooldown_->setSuffix(" s");
    this->cooldown_->setSpecialValueText("keiner");
    this->cooldown_->setToolTip(
        "So lange antwortet diese Regel im selben Kanal nicht noch einmal.");
    form->addRow("Cooldown", this->cooldown_);

    {
        this->repeatOn_ = new QCheckBox("Mehrmals hintereinander senden");
        this->repeatOn_->setToolTip(
            "Schickt dieselbe Antwort mehrmals nacheinander - etwa !prime "
            "bei jeder Werbung ein paarmal.");
        form->addRow("Wiederholen", this->repeatOn_);

        this->repeatRow_ = new QWidget;
        auto *box = new QHBoxLayout(this->repeatRow_);
        box->setContentsMargins(0, 0, 0, 0);
        this->repeat_ = new QSpinBox;
        this->repeat_->setRange(2, 20);
        this->repeat_->setSuffix(" mal");
        this->repeatGap_ = new SecondsSpinBox;
        this->repeatGap_->setRange(0.5, 600);
        box->addWidget(new QLabel("insgesamt"));
        box->addWidget(this->repeat_);
        box->addWidget(new QLabel("im Abstand von"));
        box->addWidget(this->repeatGap_);
        box->addStretch(1);
        this->repeatRow_->setToolTip(
            "Wie oft die Antwort insgesamt rausgeht, und wie lange zwischen "
            "zweien gewartet wird - mindestens eine halbe Sekunde. Ohne Mod "
            "lässt Twitch höchstens 20 Nachrichten in 30 Sekunden durch.");
        form->addRow("", this->repeatRow_);
    }

    // Test: what would be said, nothing is sent
    addHeading(editor, "Testen");
    addText(editor, "Zeigt, was gesendet würde - es geht nichts in den Chat.",
            true);
    {
        auto *row = new QWidget;
        auto *box = new QHBoxLayout(row);
        box->setContentsMargins(0, 0, 0, 0);
        this->testText_ = new QLineEdit;
        this->testText_->setPlaceholderText("Test-Nachricht im Chat");
        this->testCount_ = new QSpinBox;
        this->testCount_->setRange(1, 100000);
        this->testCount_->setValue(10);
        this->testCount_->setPrefix("Anzahl ");
        auto *run = new QPushButton("Testen");
        box->addWidget(this->testText_, 1);
        box->addWidget(this->testCount_);
        box->addWidget(run);
        editor->addWidget(row);
        this->testResult_ = new QLabel;
        this->testResult_->setWordWrap(true);
        this->testResult_->setTextInteractionFlags(Qt::TextSelectableByMouse);
        editor->addWidget(this->testResult_);
        QObject::connect(run, &QPushButton::clicked, this, [this] {
            this->showTest();
        });
        QObject::connect(this->testText_, &QLineEdit::returnPressed, this,
                         [this] {
                             this->showTest();
                         });
    }
    layout->addStretch(1);

    // Every field writes back into the chosen rule
    const auto changed = [this] {
        this->takeFields();
    };
    QObject::connect(this->ruleOn_, &QCheckBox::toggled, this, changed);
    QObject::connect(this->kind_, &QComboBox::currentIndexChanged, this,
                     changed);
    QObject::connect(this->channel_, &QLineEdit::textChanged, this, changed);
    QObject::connect(this->pattern_, &QLineEdit::textChanged, this, changed);
    QObject::connect(this->fromText_, &QLineEdit::textChanged, this, changed);
    QObject::connect(this->variants_, &QCheckBox::toggled, this, changed);
    QObject::connect(this->similar_, &QCheckBox::toggled, this, changed);
    QObject::connect(this->remember_, &QCheckBox::toggled, this, changed);
    QObject::connect(this->patternMode_, &QComboBox::currentIndexChanged, this,
                     [this](int mode) {
                         if (this->filling_)
                         {
                             return;
                         }
                         // To a regex: what the words built is where to go
                         // on from. Back to words: they start empty, as a
                         // regex cannot be turned into words.
                         if (mode == 1)
                         {
                             this->filling_ = true;
                             this->fromText_->clear();
                             this->filling_ = false;
                         }
                         this->simpleBox_->setVisible(mode == 0);
                         this->pattern_->setReadOnly(mode == 0);
                         this->pattern_->setVisible(
                             mode == 1 || !this->similar_->isChecked());
                         this->takeFields();
                     });
    QObject::connect(this->testText_, &QLineEdit::textChanged, this, [this] {
        this->showPatternState();
    });
    QObject::connect(this->count_, &QSpinBox::valueChanged, this, changed);
    QObject::connect(this->replies_, &QPlainTextEdit::textChanged, this,
                     changed);
    QObject::connect(this->delayMin_, &QDoubleSpinBox::valueChanged, this,
                     changed);
    QObject::connect(this->delayMax_, &QDoubleSpinBox::valueChanged, this,
                     changed);
    QObject::connect(this->cooldown_, &QSpinBox::valueChanged, this, changed);
    QObject::connect(this->repeatOn_, &QCheckBox::toggled, this,
                     [this, changed] {
                         this->repeatRow_->setEnabled(
                             this->repeatOn_->isChecked());
                         changed();
                     });
    QObject::connect(this->repeat_, &QSpinBox::valueChanged, this, changed);
    QObject::connect(this->repeatGap_, &QDoubleSpinBox::valueChanged, this,
                     changed);

    this->saveTimer_ = new QTimer(this);
    this->saveTimer_->setSingleShot(true);
    this->saveTimer_->setInterval(500);
    QObject::connect(this->saveTimer_, &QTimer::timeout, this, [this] {
        getSettings()->autoMessagesRules =
            AutoMessages::write(this->rules_);
    });

    this->rules_ = AutoMessages::read(s.autoMessagesRules.getValue());
    this->current_ = this->rules_.empty() ? -1 : 0;
    this->showList();
}

void AutoMessagesTab::showList()
{
    this->filling_ = true;
    this->list_->clear();
    for (const auto &rule : this->rules_)
    {
        auto *item = new QListWidgetItem(titleOf(rule));
        item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
        item->setCheckState(rule.enabled ? Qt::Checked : Qt::Unchecked);
        this->list_->addItem(item);
    }
    this->list_->setCurrentRow(this->current_);
    this->filling_ = false;
    this->showRule();
}

void AutoMessagesTab::showRule()
{
    const bool has = this->current_ >= 0 &&
                     this->current_ < static_cast<int>(this->rules_.size());
    this->editor_->setVisible(has);
    this->remove_->setEnabled(has);
    this->up_->setEnabled(has && this->current_ > 0);
    this->down_->setEnabled(
        has && this->current_ < static_cast<int>(this->rules_.size()) - 1);
    if (!has)
    {
        return;
    }

    const auto &rule = this->rules_[this->current_];
    this->filling_ = true;
    this->ruleOn_->setChecked(rule.enabled);
    this->kind_->setCurrentIndex(
        this->kind_->findData(static_cast<int>(rule.kind)));
    this->channel_->setText(rule.channel);
    // Words where the rule has them - and for a new one, which has neither
    const bool simple = !rule.text.trimmed().isEmpty() ||
                        rule.pattern.trimmed().isEmpty();
    this->patternMode_->setCurrentIndex(simple ? 0 : 1);
    this->simpleBox_->setVisible(simple);
    this->pattern_->setReadOnly(simple);
    this->fromText_->setText(rule.text);
    this->variants_->setChecked(rule.variants);
    this->similar_->setChecked(rule.similar);
    this->remember_->setChecked(rule.remember);
    this->pattern_->setText(rule.pattern);
    // With similar sentences there is no regex to look at
    this->pattern_->setVisible(!simple || !rule.similar);
    this->count_->setValue(rule.minCount);
    this->replies_->setPlainText(rule.replies.join('\n'));
    this->delayMin_->setValue(rule.delayMin);
    this->delayMax_->setValue(rule.delayMax);
    this->cooldown_->setValue(rule.cooldown);
    this->repeatOn_->setChecked(rule.repeat > 1);
    this->repeat_->setValue(std::max(2, rule.repeat));
    this->repeatGap_->setValue(std::max(0.5, rule.repeatGap));
    this->repeatRow_->setEnabled(rule.repeat > 1);
    this->filling_ = false;

    const bool chat = rule.kind == Kind::Chat;
    const bool counted = rule.kind == Kind::Gift || rule.kind == Kind::Raid;
    this->patternRow_->setVisible(chat);
    this->countRow_->setVisible(counted);
    this->countLabel_->setVisible(counted);
    this->countLabel_->setText(rule.kind == Kind::Raid
                                   ? QStringLiteral("Ab Zuschauern")
                                   : QStringLiteral("Ab Gifts"));
    this->testText_->setVisible(chat);
    this->testCount_->setVisible(counted);
    this->testResult_->clear();

    this->showPatternState();
}

void AutoMessagesTab::showPatternState()
{
    if (this->current_ < 0 ||
        this->current_ >= static_cast<int>(this->rules_.size()))
    {
        return;
    }
    const auto &rule = this->rules_[this->current_];
    if (rule.kind != Kind::Chat)
    {
        this->patternStatus_->clear();
        return;
    }
    const bool byWords = !rule.text.trimmed().isEmpty();
    const bool similar = byWords && rule.similar;
    const auto problem = similar ? QString()
                         : byWords || this->patternMode_->currentIndex() == 0
                             ? (rule.pattern.isEmpty()
                                    ? QStringLiteral("Ohne Wörter antwortet die "
                                                     "Regel nie.")
                                    : QString())
                             : AutoMessages::problemWith(rule.pattern);
    if (!problem.isEmpty())
    {
        this->patternStatus_->setText(
            QStringLiteral("<span style=\"color:#ffaa00\">%1</span>")
                .arg(problem.toHtmlEscaped()));
        return;
    }
    QString line = QStringLiteral("Muster sitzt.");
    if (similar)
    {
        // What each sentence comes down to, so it is plain what is found
        QStringList parts;
        for (const auto &sentence : rule.text.split(u','))
        {
            if (sentence.trimmed().isEmpty())
            {
                continue;
            }
            if (sentence.contains(u'&') || sentence.contains(u'*'))
            {
                parts.append(QStringLiteral("„%1“ genau so")
                                 .arg(sentence.trimmed().toHtmlEscaped()));
                continue;
            }
            const auto found =
                AutoMessages::similarOf(sentence, rule.variants);
            if (found.words.isEmpty())
            {
                continue;
            }
            QStringList shown;
            for (const auto &word : found.words)
            {
                shown.append(word.size() < 4 ? word : word + u'…');
            }
            parts.append(
                found.needed == found.words.size()
                    ? QStringLiteral("alle von: <b>%1</b>")
                          .arg(shown.join(QStringLiteral(", ")).toHtmlEscaped())
                    : QStringLiteral("mindestens %1 von: <b>%2</b>")
                          .arg(found.needed)
                          .arg(shown.join(QStringLiteral(", ")).toHtmlEscaped()));
        }
        line = parts.isEmpty()
                   ? QStringLiteral("<span style=\"color:#ffaa00\">Der Satz "
                                    "hat nur Füllwörter - schreib ein Wort "
                                    "dazu, das etwas sagt.</span>")
                   : QStringLiteral("Erkennt Nachrichten mit ") +
                         parts.join(QStringLiteral(" · oder ")) + u'.';
    }
    // ChattiFlexii: the test message below, tried against this rule as it
    // is typed - no need to press Testen to see whether it is found
    const auto sample = this->testText_->text();
    if (!sample.trimmed().isEmpty())
    {
        line += AutoMessages::matches(rule, sample)
                    ? QStringLiteral(" <span style=\"color:#3ecf8e\">✓ Die "
                                     "Test-Nachricht wird erkannt.</span>")
                    : QStringLiteral(" <span style=\"color:#ffaa00\">✗ Die "
                                     "Test-Nachricht wird nicht erkannt.</span>");
    }
    else
    {
        line += QStringLiteral(" Unten eine Test-Nachricht eintippen, um es "
                               "auszuprobieren.");
    }
    this->patternStatus_->setText(line);
}

void AutoMessagesTab::takeFields()
{
    if (this->filling_ || this->current_ < 0 ||
        this->current_ >= static_cast<int>(this->rules_.size()))
    {
        return;
    }
    auto &rule = this->rules_[this->current_];
    const auto oldKind = rule.kind;
    rule.enabled = this->ruleOn_->isChecked();
    rule.kind = static_cast<Kind>(this->kind_->currentData().toInt());
    rule.channel = this->channel_->text().trimmed().toLower();
    rule.remember = this->remember_->isChecked();
    if (this->patternMode_->currentIndex() == 0)
    {
        // Built from the words - shown below them, as a regex to go on from
        rule.text = this->fromText_->text();
        rule.variants = this->variants_->isChecked();
        rule.similar = this->similar_->isChecked();
        rule.pattern = AutoMessages::patternFromText(rule.text, rule.variants);
        this->pattern_->setVisible(!rule.similar);
        const QSignalBlocker blocker(this->pattern_);
        this->pattern_->setText(rule.pattern);
    }
    else
    {
        rule.text.clear();
        rule.variants = false;
        rule.pattern = this->pattern_->text();
    }
    rule.minCount = this->count_->value();
    rule.replies.clear();
    for (const auto &line : this->replies_->toPlainText().split('\n'))
    {
        if (!line.trimmed().isEmpty())
        {
            rule.replies.append(line.trimmed());
        }
    }
    rule.delayMin = this->delayMin_->value();
    rule.delayMax = this->delayMax_->value();
    rule.cooldown = this->cooldown_->value();
    rule.repeat = this->repeatOn_->isChecked() ? this->repeat_->value() : 1;
    rule.repeatGap = this->repeatGap_->value();

    // The line in the list follows, without rebuilding it (that would take
    // the focus out of the field being typed in)
    if (auto *item = this->list_->item(this->current_))
    {
        const QSignalBlocker b(this->list_);
        item->setText(titleOf(rule));
        item->setCheckState(rule.enabled ? Qt::Checked : Qt::Unchecked);
    }
    if (rule.kind != oldKind)
    {
        this->showRule();  // other fields belong to another kind
    }
    else if (rule.kind == Kind::Chat)
    {
        this->showPatternState();
    }
    this->save();
}

void AutoMessagesTab::save()
{
    this->saveTimer_->start();
}

void AutoMessagesTab::showTest()
{
    if (this->current_ < 0 ||
        this->current_ >= static_cast<int>(this->rules_.size()))
    {
        return;
    }
    const auto &rule = this->rules_[this->current_];
    AutoMessages::Event event{
        .kind = rule.kind,
        .channel = rule.channel.isEmpty() ? QStringLiteral("zarbex")
                                          : rule.channel,
        .login = QStringLiteral("testuser"),
        .displayName = QStringLiteral("TestUser"),
        .text = this->testText_->text(),
        .count = rule.kind == Kind::Gift || rule.kind == Kind::Raid
                     ? this->testCount_->value()
                     : 1,
        .months = 12,
    };

    // Against every rule, as it would happen - another may win
    const auto index =
        AutoMessages::pick(this->rules_, event, {}, QDateTime::currentDateTimeUtc());
    if (!index)
    {
        this->testResult_->setText(
            "Keine Regel antwortet darauf (aus, anderer Kanal, Muster passt "
            "nicht, Anzahl zu klein oder keine Antwort eingetragen).");
        return;
    }
    const auto &winner = this->rules_[*index];
    QStringList out;
    for (const auto &reply : winner.replies)
    {
        out.append(QStringLiteral("„%1“").arg(
            AutoMessages::fill(reply, event).toHtmlEscaped()));
    }
    this->testResult_->setText(
        QStringLiteral("%1nach %2–%3 s eine davon: %4")
            .arg(static_cast<int>(*index) == this->current_
                     ? QString()
                     : QStringLiteral("Regel %1 gewinnt – ")
                           .arg(*index + 1),
                 QString::number(std::min(winner.delayMin, winner.delayMax),
                                 'f', 1),
                 QString::number(std::max(winner.delayMin, winner.delayMax),
                                 'f', 1),
                 out.join(QStringLiteral(" / "))));
}

}  // namespace chatterino
