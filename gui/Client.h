// GPLv2+
#pragma once
#include "csipe.h"
#include "Recordings.h"
#include "Organization.h"
#include "SignIn.h"
#include <QObject>
#include <QMap>
#include <QSet>
#include <QTimer>
#include <QUrl>
#include <atomic>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <QVariant>
#if defined(SFB_QT_MEDIA)
#include "ShareOverlay.h"
#endif

class Client final : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString state READ state NOTIFY stateChanged)
    Q_PROPERTY(QString error READ error NOTIFY errorChanged)
    // The page of the system settings where the error is put right, if there is one.
    Q_PROPERTY(QString errorSettings READ errorSettings NOTIFY errorChanged)
    Q_PROPERTY(QString account READ account NOTIFY stateChanged)
    Q_PROPERTY(bool demo READ demo NOTIFY stateChanged)
    Q_PROPERTY(QVariantList people READ shownPeople NOTIFY listsChanged)
    Q_PROPERTY(QVariantList callHistory READ shownCalls NOTIFY listsChanged)
    Q_PROPERTY(QVariantMap current READ current NOTIFY peopleChanged)
    Q_PROPERTY(QVariantList messages READ messages NOTIFY messagesChanged)
    Q_PROPERTY(QString selected READ selected NOTIFY selectedChanged)
    Q_PROPERTY(int presence READ presence NOTIFY peopleChanged)
    Q_PROPERTY(QVariantMap data READ data NOTIFY peopleChanged)
    // The manager and the employees for the contact card, as asked by organization().
    Q_PROPERTY(QVariantMap staff READ organizationInfo NOTIFY organizationChanged)
    // The pictures of the open invitation; apart from the data, which is read again too often for them.
    Q_PROPERTY(QStringList invitationPictures READ invitationPictures NOTIFY invitationPicturesChanged)
    Q_PROPERTY(QVariantMap settings READ settings NOTIFY settingsChanged)
    Q_PROPERTY(QStringList log READ log NOTIFY logChanged)
    Q_PROPERTY(Recordings *recordings READ recordings CONSTANT)
public:
    Client();
    ~Client() override;
    QString state() const { return mode; }
    QString error() const { return problem; }
    QString errorSettings() const { return problemSettings; }
    QString account() const { return user; }
    bool demo() const { return offlineDemo; }
    int presence() const { return ownStatus; }
    QString selected() const { return active; }
    QVariantList people() const;
    QVariantList callHistory() const;
    // For QML, which reads a list property anew for every element it touches:
    // the lists are made once per change, not once per element.
    QVariantList shownPeople() const;
    QVariantList shownCalls() const;
    QVariantMap current() const;
    QVariantList messages() const;
    Q_INVOKABLE QVariantList messagesFor(const QString &id) const;
    Q_INVOKABLE QVariantMap personFor(const QString &id) const;
    int badgeCount() const;
    enum class CallTone { Silent, Ringback, Incoming };
    CallTone callTone() const;
    Q_INVOKABLE void login(QString address, QString loginName, QString password, QString host, QString port);
    Q_INVOKABLE void startDemo();
    Q_INVOKABLE void logout(bool explicitExit=true);
    Q_INVOKABLE void select(QString id);
    Q_INVOKABLE bool send(QString id, QString text, bool important = false);
    // An undelivered message of mine, sent once more.
    Q_INVOKABLE void resend(QString id, qint64 date);
    // My reaction to a message. Between BizLink users "" takes it back. Other clients
    // and group chats get "text", a message with a quote: here it stays out of the
    // chat, and the reaction shows on the message all the same.
    Q_INVOKABLE void react(QString id, qint64 date, QString emoji, QString text = {});
    // A delivered text message of mine to a person, for an hour. With BizLink there it changes on
    // both sides, and "" deletes it. Other clients get "correction", a message that is not shown here.
    Q_INVOKABLE bool canEdit(QString id, qint64 date) const;
    // Whether it is a BizLink that has the message. One that has read it does, though a phone with
    // Skype may answer for the person now: then the change waits for that BizLink.
    Q_INVOKABLE bool editsBoth(QString id, qint64 date) const;
    Q_INVOKABLE bool edit(QString id, qint64 date, QString text, QString correction = {});
    Q_INVOKABLE void setDraft(QString id, QString text);
    // Back into a meeting or a group chat of the history, while the server still has it.
    Q_INVOKABLE void returnTo(QString id);
    Q_INVOKABLE QString draft(QString id) const;
    Q_INVOKABLE void dismiss();
    QVariantMap data() const;
    QVariantMap settings() const;
    // For a value read once: a binding on it does not follow the setting.
    Q_INVOKABLE QVariant savedSetting(QString key) const { return settings().value(key); }
    QStringList log() const { return journal; }
    Recordings *recordings() { return &recorded; }
    Q_INVOKABLE void deleteRecording(QString file);
    // Asks where to; false if it was not saved.
    Q_INVOKABLE bool saveTranscript(QString file);
    Q_INVOKABLE void setting(QString key, QVariant value);
    Q_INVOKABLE void status(int activity, QString note);
    Q_INVOKABLE void contact(QString action, QString id, QString group);
    // The privacy level of a person (sfb_access), -1 = automatic
    Q_INVOKABLE void privacy(QString id, int level);
    Q_INVOKABLE void search(QString query);
    // Who leads the person; whole: all the managers above and the employees too.
    Q_INVOKABLE void organization(QString id, bool whole);
    Q_INVOKABLE void openColleague(QString id, QString name);
    QVariantMap organizationInfo() const;
    QStringList invitationPictures() const { return pictures; }
    Q_INVOKABLE void group(QString action, QString id, QString value);
    Q_INVOKABLE void meeting(QString link, bool audio);
    Q_INVOKABLE void startMeeting(bool audio);   // a new one, with nobody invited yet
    // A meeting for later in the calendar, with a link to a new Skype meeting if "skype": "title", "start", "end" (Unix time),
    // the rest as Calendar::createRequest() takes it. How it goes is in data.plan: "state" (busy, done, failed),
    // "error", "link".
    Q_INVOKABLE void planMeeting(QVariantMap meeting);
    Q_INVOKABLE void forgetPlan();
    // When these people are busy between two moments (Unix time), into data.availability: by their uri, "state"
    // (checking, known, unknown) and "slots". Asked once for each until the time changes; nobody clears it.
    Q_INVOKABLE void checkPeople(QStringList people, double from, double to);
    // My answer to the invitation: "accept", "tentative" or "decline". The organizer gets it by mail, with the text.
    // How it goes is in data.reply: "id" of the meeting, "state" (busy, failed), "error".
    Q_INVOKABLE void answerMeeting(QString id, QString answer, QString text = {});
    // For presenters: "mute", "present", "attend", "remove" a person, "muteAll", "attendAll", "lock", "unlock".
    Q_INVOKABLE void manageMeeting(QString room, QString action, QString person = {});
    // A link opened in another program: asked about once there is a connection to join through.
    void openLink(const QUrl &link);
    Q_INVOKABLE QString takeLink();
    Q_INVOKABLE bool canJoin(const QString &link) const;   // a web link to a Skype meeting, while online
    Q_INVOKABLE void media(QString action, QString key);
    // Add a person to the call; a direct call becomes a conference.
    // The mouse (pixels of the picture) and the keyboard for a screen under our control: sfb_input.
    Q_INVOKABLE void screenInput(QString key, int kind, int x, int y, int value);
    Q_INVOKABLE void addToCall(QString key, QString person);
    // Screen sharing: list the displays (with previews), then share the chosen one.
    Q_INVOKABLE void listScreens();
    Q_INVOKABLE void shareScreen(QString key, qint64 display, bool control = false);   // control: over RDP
    Q_INVOKABLE void file(QString action, QString key, QUrl path);
    Q_INVOKABLE void answer(QString token, bool yes);
    Q_INVOKABLE QString presenceTone(int status) const;
    Q_INVOKABLE QString presenceGlyph(int status) const;
    Q_INVOKABLE QString presenceImage(QString color, QString mark, bool dark) const;
    Q_INVOKABLE QString symbol(QString name,QString color) const;
    Q_INVOKABLE void copy(QString text);
    Q_INVOKABLE bool pasteImage(QString recipient = {});
    Q_INVOKABLE void openFile(QString path);
    Q_INVOKABLE QString dataSize(qint64 bytes) const;
    Q_INVOKABLE void chooseWallpaper();
    // Sounds for "notifySound" and "ringtone": the built-in ones, the system's, a file.
    Q_INVOKABLE QVariantList soundChoices(QString kind) const;
    Q_INVOKABLE void chooseSound(QString kind);
    Q_INVOKABLE void previewSound(QString kind, QString id);
    Q_INVOKABLE QString soundName(QString id) const;
    // Where received files go: the setting, or Downloads/BizLink.
    Q_INVOKABLE QString downloadFolder() const;
    Q_INVOKABLE void chooseDownloadFolder();
    bool useWallpaper(const QString &image);
    void activateNotification(QString target);
    Q_INVOKABLE void reveal(QString path);
    // Opens the folder of the protocol log; when there is no file, says why.
    Q_INVOKABLE QString showLog();
    Q_INVOKABLE void refreshCalendar();
    Q_INVOKABLE void meetingDetails(QString id);
    Q_INVOKABLE void restoreLogin();
    Q_INVOKABLE void typing(bool on, QString recipient = {});
    Q_INVOKABLE void retry();
    Q_INVOKABLE void clearCalls(QString id, qint64 start = 0);
    Q_INVOKABLE void activeWindow(bool visible);
    // A notice or file line from the history, in the interface language.
    Q_INVOKABLE QString shown(const QString &text) const { return storedText(text); }
    static QString storedText(const QString &text);
    static QString nativeText(const QString &text);
    QString withNames(const QString &text) const;
    // "Not delivered: the person is offline", as the core says it or older history kept it.
    static bool undeliveredOffline(const QString &text);
    // Bold, italic, underline and strikethrough of an incoming HTML message as *…*, _…_, __…__ and ~…~.
    static QString markedText(const QString &html, const QString &plain);
public Q_SLOTS:
    void power(bool sleeping);
    void updateIdle(double seconds);
    void updateMirrored(bool on);
Q_SIGNALS:
    void settingsChanged();
    void logChanged();
    void notification(QString title, QString text, QString id);
    void question(QString token, QString text, QString yes, QString no);
    void questionClosed(QString token);
    void showChat();
    void openMeeting(QString id);
    void linkOpened();
    void raiseWindow();
    void stateChanged();
    void errorChanged();
    void peopleChanged();
    void listsChanged();   // follows peopleChanged, once the lists for QML are dropped
    void selectedChanged();
    void organizationChanged();
    void invitationPicturesChanged();
    void meetingMoved(QString from, QString to);
    void messagesChanged();
    void draftChanged(QString id);
    // Play a sound of a kind ("notifySound", "ringtone") once, from Settings.
    void soundRequested(QString kind, QString id);
private:
    friend class UiTest;
    void checkReminders(qint64 timestamp);
    // My messages to a person count as read. With a mark from BizLink on their side
    // (a read receipt), up to the message it names; without one, the person answered
    // or is typing: every delivered message so far.
    void markRead(const QString &id, const QString &receipt = {});
    // A BizLink on the other side learns what I have seen of the person's messages.
    void sendReceipt(const QString &id);
    // The same mark on both sides for the same message text.
    static QString readMark(const QString &text);
    // The mark of a message: an edited one keeps that of its first text.
    static QString textMark(const QVariantMap &message);
    QString typingTo;
    // Names a message to the other side: its mark, how many newer ones read the
    // same, and whether the one who reacts wrote it.
    static QString reactionMark(const QVariantMap &message);
    static QString reactionTarget(const QVariantList &items, int index);
    static bool validReaction(const QString &emoji);
    void reactByMessage(const QString &id, qint64 date, const QString &emoji, const QString &text);
    void deliver(const QString &id, const QString &text, const QVariantMap &fields = {});
    // What became of the message of mine with this number (its date): "ok", "failed" or "unknown".
    void settle(const QString &id, qint64 number, const QString &receipt, const QString &failure = {});
    void sendReaction(const QString &id, qint64 date, int attempt = 0);
    void resendReactions(const QString &id);
    void reactionEvent(const QString &id, const QString &target, const QString &emoji, bool confirmed);
    // A message that only carries a reaction or a correction to another client: not shown.
    static bool carrier(const QVariantMap &message) { return message.contains("reactionFor") || message.contains("editFor"); }
    static void change(QVariantMap &message, const QString &text, int revision);
    void sendEdit(const QString &id, qint64 date, int attempt = 0);
    void resendEdits(const QString &id);
    void editEvent(const QString &id, const QString &target, const QByteArray &text, int revision, int answer);
    void attachment(QString id, bool incoming, QString name, QString path, qint64 size);
    struct Person {
        QString name, draft, photo, conferenceKey, receiptSent;
        QString focus;             // the address to join it at; older history has only the key
        QString link;              // its web address, as the server told
        QVariantMap fields;
        QSet<QString> members;
        QVariantMap memberNames;   // as the meeting told them: most are not contacts
        // Who is in the meeting now: more than its chat has, some come by phone.
        struct Attendee { QString name; bool audio = false, camera = false; quint32 audioId = 0, videoId = 0; bool muted = false; };
        QMap<QString, Attendee> attendees;
        QSet<QString> presenters;  // of them
        bool locked = false;       // nobody else can join
        void *chat = nullptr;
        bool multi = false, meeting = false, typing = false;
        QSet<QString> groups;
        int status = 0, unread = 0;
        int access = 0;            // privacy level (sfb_access), 0 = not told by the server
        bool accessAuto = false;   // the organization's, not set for the person
        QVariantList items;
        qint64 order = 0, lastActive = 0;
    };
    QMap<QString, Person> peers;
    // People whose last message or call came from BizLink, kept with the history.
    QSet<QString> bizlinkUsers;
    // The same for SkyWork Business, another client with its own badge.
    QSet<QString> skyworkUsers;
    // And for the Microsoft client.
    QSet<QString> skypeUsers;
    bool unknownClient(const QString &id, const Person &p) const;
    // Asked for their client in this session (once each).
    QSet<QString> probed;
    // Those whose client named itself since they were asked, those who did not answer, and those
    // whose status looks like Skype on a computer, which never answers: the last two
    // together outweigh the client seen before.
    QSet<QString> answered, silent, skypeStatus;
    // Those whose status names no device: Skype always names it, BizLink does not.
    QSet<QString> noDevice;
    QHash<QString,int> askedAgain;
    void probeAgain(const QString &id);
    void setClientOf(const QString &id, int kind);
    void probeUnanswered(const QString &id);
    bool canProbe(const QString &id) const;
    void probe(const QString &id);
    QString nextProbe() const;
    // People outside the contact list whose status is asked for.
    QStringList strangers() const;
    void askStrangers();
    // Audio calls waiting for their new conversation to open: person, asked at.
    QList<QPair<QString, qint64>> callChats;
    // The conversation made for a call with a person: person -> room.
    QMap<QString, QString> callRooms;
    QString callRoomFor(const QString &id) const;
    // The conversation of the history the user is returning to, until it opens or fails.
    QString returning;
    QTimer returnWait;
    static bool canReturn(const Person &p);
    static QString focusOf(const Person &p);
    static QString organizerOf(const Person &p);
    QString joinLink(const Person &p) const;   // to invite others by; the web address when known
    QString waitingLink;
    void returnFailed(const QString &reason = {});
    QString meetingRoomFor(const QString &id) const;
    QString joinedRoomFor(const QString &link) const;
    void meetingOpened(const QString &room);
    // The conversation of the conference that is to replace a direct call.
    QString addingRoom;
    QString active, user, problem, problemSettings, mode = "login";
    bool offlineDemo = false;
    int ownStatus = 0;
    qint64 sequence = 0, lastSent = 0;
    sfb_client *client = nullptr;
    QTimer pump, deadline, refresh, draftPause;
    mutable std::optional<QVariantList> peopleShown, callsShown;
    QString ownNote, ownName, profile, loginName, hostName, servicePort, historyFile;
    QByteArray credential;
    bool kerberos = false;   // signed in with the ticket of the system: no login, no password
    bool browser = false;    // signed in on a page of the organization: no login, no password either
    SignIn pageSignIn;
    bool pageDeclined = false;   // the user closed the page while online: not shown again until the next connection
    void signInNeeded(const QUrl &page, const QString &resource);
    void signedInOnPage(const QString &resource);
    void pageFailed(const QString &reason, bool cancelled, bool network);
    static QString slotFor(const QString &id, const QString &name, const QString &host, const QString &port, bool browser);
    QVariantList meetings, recentCalls, directory;
    QVariantList screens;
    QString screensState, screensError;
    QMap<QString, QString> calendarTitles, conferenceTopics;
    QMap<QString, QVariantMap> calls, transfers;
    Recordings recorded;
    void record(const QString &key, bool on);
    // Tells the others in the chat of the call; not send(): what is being typed there stays.
    void tellOfRecording(const QVariantMap &call, bool on);
    // Whose sound of the conference this is, for the text of the recording. Not mine.
    QString voiceOf(const QVariantMap &call, quint32 source) const;
    void noteVoice(QVariantMap &call);
    qint64 transferSerial = 0;
    QMap<QString,void *> requests;
    QStringList journal;
    QString calendarError, ews, updated;
    class QNetworkAccessManager *exchange=nullptr;
    unsigned calendarGeneration=0;
    // People of the organization by the address they were asked by, for this session.
    QMap<QString, Organization::Person> staff;
    QMap<QString, QString> staffPhotos;   // empty: there is none
    QSet<QString> staffAsked, staffFailed;
    QString staffOf;
    bool staffWhole=false;
    qint64 staffSince=0;
    QString staffKey(const QString &id) const;
    bool samePerson(const QString &a, const QString &b) const;
    QList<Organization::Mailbox> reports(const QString &key) const;
    QList<Organization::Mailbox> managers(const QString &key) const;
    void organizationStep();
    void askStaff(const QString &key, int attempt);
    void askStaffPhoto(const QString &key);
    QVariantMap staffRow(const Organization::Mailbox &box) const;
    static QString avatarSource(const QByteArray &picture);
    // A request to Exchange; the answer is empty after an error, and none comes after a disconnect.
    using ExchangeAnswer=std::function<void(const QByteArray &)>;
    void askExchange(const QByteArray &body, ExchangeAnswer done);
    QMap<int, ExchangeAnswer> exchangeAnswers;
    int exchangeSerial=0;
    QString exchangeProblem;   // why the answer is empty, while its handler runs
    void exchangeAnswered(int serial, const QByteArray &body, const QString &problem = {});
    QVariantMap plan, planned;   // for the form; the meeting on its way to the calendar
    qint64 planSerial=0;
    QVariantMap availability;
    qint64 availabilityFrom=0;
    QVariantMap reply;     // my answer to an invitation, on its way or failed
    QVariantMap replied;   // the meeting answered: Exchange may give it another id
    void meetingAnswered(const QString &id, const QString &answer);
    void planFailed(const QString &reason);
    void sendPlan(const QVariantMap &meeting);
    void conferencePlanned(const QString &uri, const QString &link, const QString &reason);
    class QNetworkAccessManager *staffNet=nullptr;
    class QNetworkAccessManager *exchangeManager(const QUrl &endpoint);
    class QNetworkReply *postExchange(class QNetworkAccessManager *net, const QUrl &endpoint, const QByteArray &body);
    QSet<QString> cameras, reminded;
    qint64 nextRefresh=0;
    qint64 searchToken = 0;
    bool asleep=false;
    qint64 idleCheck=0;
    void checkIdle();
    void watchPower();
    void watchNetwork();
    QTimer offlineGrace, noticeTime;
    // The user's own status before the connection dropped, put back after reconnecting.
    int resumeStatus = 0;
    static int publishableStatus(int activity);
    bool resumeIdle = false;
    QString resumeNote;
    bool focused = true, wasOnline = false, idleAway = false;
    bool present = false;     // uses the computer now, as the core was told
    bool inactive = false;    // told by the state of the computer, the user's own stays
    bool mirrored = false;    // the screen is duplicated, on a projector for one
    int beforeMirror = 0;     // the status "do not disturb" has replaced for that time
    int idleMinutes(const char *key) const;
    int attempts = 0;
    std::atomic_uint epoch{0};
    QTimer periodic, reconnect, persist, probing, asking;
    void reset(bool keepLog = false);
    void disconnectCore();
    void connected();
    // retryForever: a network failure after a good sign-in, so keep trying.
    void lost(QString reason, bool retryForever = true);
    bool signInAgain(const QString &reason);
    void tick();
    void loadHistory();
    static QString finishedCallNotice(qint64 seconds);
    static bool repairCallNotice(QVariantMap &message);
    bool recoverCallDurations();
    void saveHistory();
    // Group conversations are keyed by their live session: a finished one gets
    // a key of its own, so that a new session never lands in it.
    void archiveRoom(const QString &room);
    void saveSoon();
    void recordLog(QString text);
    void handleExtra(const sfb_event &);
    void handleMedia(const sfb_event &);
    void watchCameras();
    void mediaAction(QString action, QString key);
    void video(void *,int);
    void closeMedia();
#if defined(SFB_QT_MEDIA)
    // The frame and the drawing panel over the screen being shown, by call.
    std::map<QString,std::unique_ptr<ShareOverlay::Handle>> overlays;
    static void screenShown(void *self,void *call,int area,int x,int y);
#endif
    void requestCalendar(QString id={});
    void setMeetings(QVariantList rows);
    QString conferenceTitle(const QString &key) const;
    QString requestedMeeting;
    QVariantMap invitation;
    QString picturesOf;   // the meeting whose pictures are here or on the way
    QStringList pictures;
    void askPictures(const QString &id);
    static QString pictureSource(const QByteArray &file);
    void demoExtras();
    // A notice goes away by itself in 20 seconds, unless it "stays".
    void warn(const QString &reason, bool stays = false);
    void append(const QString &id, QString text, bool mine, QString time = {}, QString receipt = {}, QVariantMap fields = {});
    QVariantMap info(const QString &id, const Person &p) const;
    QVariantList attendees(const Person &p) const;
    QString othersTitle(const Person &room) const;
    QStringList memberTitles(const Person &room) const;
    static void event(void *, const sfb_event *);
    void handle(const sfb_event &);
};
