#pragma once

#include <QObject>

// The chat's rules: the event reducer, turns, history, export, parsing and the thread's rows.
// (The cases live in tst_logic.cpp, which moc does not read: it trips over raw strings in macros.)
class TestLogic : public QObject
{
    Q_OBJECT

public:
    // PSI's time zone, spelled out so that it needs no time zone database
    static void initMain() { qputenv("TZ", "CET-1CEST,M3.5.0,M10.5.0/3"); }

private slots:
    void readsTheConnectionBobPrints();
    void splitsTheEventStream();
    void streamsTextDeltasIntoThePart();
    void ignoresEventsItDoesNotUse();
    void keepsMessagesInIdOrder();
    void tracksRequestsUntilAnswered();
    void dropsWhatAStoppedAnswerAsked();
    void dropsADeletedSession();
    void findsTheChatASubAgentWorksFor();
    void recordsSessionErrorsInWords();
    void groupsTheStepsOfEachPrompt();
    void endsATurnThatBrokeOff();
    void findsTheTurnThatRuns();
    void formatsNumbers();
    void takesTheChatsOwnPrompts();
    void stepsThroughEarlierPrompts();
    void exportsTheChatAsMarkdown();
    void groupsChatsByDay();
    void numbersADownloadThatExists();
    void keepsADraggedWidthInTheWindow();
    void splitsCodeBlocksOutOfMarkdown();
    void describesPermissionRequests();
    void makesToolTextReadable();
    void buildsTheThreadsRows();
    void showsWhatRunsWhileAPromptWaits();
    void keepsTheThreadsRowsRightAsTheChatChanges();
    void opensACompactionSummaryOntoAllItsParts();
    void marksWhereAChatWasCompacted();
    void showsAnEmptyChatAndASubAgentsSteps();
    void keepsTheChatListsRowsWhenTheOrderChanges();
    void readsAndSavesSettings();
};
