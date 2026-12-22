import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Bob.Backend

// OpenCode's question to the user: pick from its options, or type an answer.
RequestCard {
    id: card

    required property var request
    // the answer is on its way
    required property bool answering
    readonly property var questions: request.questions ?? []
    // chosen labels and typed answers, per question
    property var answers: questions.map(() => [])
    property var custom: questions.map(() => "")
    readonly property bool complete: questions.every((_, i) => answers[i].length > 0 || custom[i] !== "")

    function setAnswer(qi, labels) {
        answers = answers.map((list, i) => i === qi ? labels : list)
    }
    function setCustom(qi, text) {
        custom = custom.map((typed, i) => i === qi ? text : typed)
    }
    function reply() {
        if (complete && !answering)
            Chat.replyQuestion(request.id, answers.map((list, i) => custom[i] ? [...list, custom[i]] : list))
    }

    Repeater {
        model: card.questions
        delegate: ColumnLayout {
            id: question
            required property var modelData
            required property int index
            readonly property bool multiple: !!modelData.multiple
            Layout.fillWidth: true
            Layout.bottomMargin: 6
            spacing: 6
            RowLayout {
                spacing: 8
                Icon {
                    name: "question"
                    color: Theme.info
                }
                Text {
                    Layout.fillWidth: true
                    text: question.modelData.question
                    textFormat: Text.PlainText
                    color: Theme.text
                    font.pixelSize: 14
                    font.weight: Font.DemiBold
                    wrapMode: Text.Wrap
                }
            }
            Repeater {
                model: question.modelData.options ?? []
                delegate: AbstractButton {
                    id: option
                    required property var modelData
                    readonly property bool chosen: card.answers[question.index].includes(modelData.label)
                    Layout.fillWidth: true
                    horizontalPadding: 10
                    verticalPadding: 7
                    focusPolicy: Qt.TabFocus
                    onClicked: {
                        const labels = card.answers[question.index]
                        if (question.multiple) {
                            card.setAnswer(question.index, chosen ? labels.filter(label => label !== modelData.label)
                                                                  : [...labels, modelData.label])
                        } else {
                            // one answer only: an option replaces what was typed, and the other way round
                            typed.clear()
                            card.setAnswer(question.index, [modelData.label])
                        }
                    }
                    Accessible.role: question.multiple ? Accessible.CheckBox : Accessible.RadioButton
                    Accessible.name: modelData.label
                    Accessible.description: modelData.description ?? ""
                    Accessible.checkable: true
                    Accessible.checked: chosen
                    HoverHandler {
                        cursorShape: Qt.PointingHandCursor
                    }
                    background: Rectangle {
                        radius: Theme.radiusSmall
                        color: option.chosen ? Theme.accentSoft : "transparent"
                        border.color: option.chosen ? Theme.accent : Theme.border
                        FocusRing {
                            visible: option.visualFocus
                        }
                    }
                    contentItem: RowLayout {
                        spacing: 8
                        Rectangle {
                            Layout.alignment: Qt.AlignTop
                            Layout.topMargin: 2
                            implicitWidth: 14
                            implicitHeight: 14
                            radius: question.multiple ? 3 : 7
                            color: option.chosen ? Theme.accent : Theme.surface
                            border.color: option.chosen ? Theme.accent : Theme.borderStrong
                        }
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 0
                            Text {
                                Layout.fillWidth: true
                                text: option.modelData.label
                                textFormat: Text.PlainText
                                color: Theme.text
                                wrapMode: Text.Wrap
                            }
                            Text {
                                visible: !!option.modelData.description
                                Layout.fillWidth: true
                                text: option.modelData.description ?? ""
                                textFormat: Text.PlainText
                                color: Theme.text3
                                font.pixelSize: 12
                                wrapMode: Text.Wrap
                            }
                        }
                    }
                }
            }
            AppTextField {
                id: typed
                visible: question.modelData.custom !== false
                Layout.fillWidth: true
                placeholderText: qsTr("Or type your own answer")
                onTextChanged: {
                    card.setCustom(question.index, text.trim())
                    if (!question.multiple && text.trim())
                        card.setAnswer(question.index, [])
                }
                onAccepted: card.reply()
            }
        }
    }
    RowLayout {
        spacing: 8
        AppButton {
            text: qsTr("Answer")
            variant: "primary"
            enabled: card.complete && !card.answering
            onClicked: card.reply()
        }
        AppButton {
            text: qsTr("Dismiss")
            enabled: !card.answering
            onClicked: Chat.rejectQuestion(card.request.id)
        }
    }
}
