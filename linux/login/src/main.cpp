// SPDX-License-Identifier: LicenseRef-XyldaraOS-Proprietary
// XYLDARA OS lock screen and login screen (0.7.0).
//
// xyldara-lockscreen is a Wayland client for the ext-session-lock-v1 protocol.
// labwc hides all normal windows and sends input only to the lock surface
// while the session is locked. The same program serves two modes:
//   xyldara-lockscreen              lock the running session (Super+L, Power > Lock)
//   xyldara-lockscreen --login      XYLDARA OS login screen, started by xyldara-login
// Passwords are checked with PAM (service "xyldara-login") for the selected
// account. In login mode the screen lists the accounts from /etc/passwd
// (root when it has a usable password hash, and normal users with a login
// shell) as a session picker: one chip
// per account, selected with a mouse click or Left/Right. The selected name
// is checked with PAM and written to the result file ("ok" and "user=NAME")
// so xyldara-login can start xyldara-session as that account. The screen is drawn
// with QPainter into wl_shm buffers, so it needs no GPU and no extra toolkit.
// The login screen hint names the image: the live ISO shows "Developer preview
// live image", and an installed system (manifest /etc/xyldara/install.json)
// shows "Installed system" (the installer creates a real user and locks root,
// so the live preview accounts are not shown there).
// Pointer input uses wl_pointer: a click on a user chip selects the account
// and focuses the password field, a click on the password field focuses it
// (red ring and blinking caret), a click outside unfocuses it, and typing is
// accepted only while it is focused (it starts focused, so keyboard-only
// sign-in still works at once).
#include <QDateTime>
#include <QFile>
#include <QFileInfo>
#include <QFont>
#include <QFontMetrics>
#include <QGuiApplication>
#include <QImage>
#include <QLinearGradient>
#include <QList>
#include <QPainter>
#include <QPainterPath>
#include <QPolygonF>
#include <QRadialGradient>
#include <QString>
#include <QStringList>

#include <security/pam_appl.h>
#include <wayland-client.h>
#include <xkbcommon/xkbcommon.h>

#include "ext-session-lock-v1-client-protocol.h"

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <linux/input-event-codes.h>
#include <poll.h>
#include <pwd.h>
#include <sys/mman.h>
#include <unistd.h>
#include <vector>

namespace {

const char *kVersion = "0.7.0";

struct Output {
    uint32_t globalName = 0;
    wl_output *output = nullptr;
    int modeWidth = 0;
    int modeHeight = 0;
    wl_surface *surface = nullptr;
    ext_session_lock_surface_v1 *lockSurface = nullptr;
    int width = 0;
    int height = 0;
    bool configured = false;
    QRectF fieldRect;
    std::vector<QRectF> userRects;
};

struct ShmBuffer {
    wl_buffer *buffer = nullptr;
    void *data = nullptr;
    size_t size = 0;
};

struct State {
    bool loginMode = false;
    bool installed = false;   // /etc/xyldara/install.json exists (installed system)
    QString resultPath;

    wl_display *display = nullptr;
    wl_registry *registry = nullptr;
    wl_compositor *compositor = nullptr;
    uint32_t compositorVersion = 1;
    wl_shm *shm = nullptr;
    wl_seat *seat = nullptr;
    wl_keyboard *keyboard = nullptr;
    wl_pointer *pointer = nullptr;
    Output *pointerOutput = nullptr;
    double pointerX = 0.0;
    double pointerY = 0.0;
    ext_session_lock_manager_v1 *lockManager = nullptr;

    std::vector<Output *> outputs;
    ext_session_lock_v1 *lock = nullptr;
    bool locked = false;
    bool lockFailed = false;

    xkb_context *xkbContext = nullptr;
    xkb_keymap *xkbKeymap = nullptr;
    xkb_state *xkbState = nullptr;

    QString user;
    QStringList accounts;   // login mode: session picker choices (root first)
    int selectedUser = 0;
    QString password;
    QString error;
    bool caretOn = true;
    bool fieldFocused = true;
    bool dirty = true;
    bool readyLogged = false;

    bool done = false;
    int exitCode = 0;
};

State *g_state = nullptr;

void logLine(const QByteArray &line)
{
    fprintf(stderr, "%s\n", line.constData());
    fflush(stderr);
    const int fd = ::open("/dev/kmsg", O_WRONLY | O_APPEND | O_CLOEXEC);
    if (fd >= 0) {
        QByteArray msg = QByteArrayLiteral("<4>") + line + '\n';
        const ssize_t ignored = ::write(fd, msg.constData(), size_t(msg.size()));
        static_cast<void>(ignored);
        ::close(fd);
    }
}

// True when /etc/shadow has no usable password hash for the account (locked
// with '!' or '*', or empty). The login manager runs as root, so it can read
// /etc/shadow; an installed system locks root and the picker hides it.
bool accountLocked(const QString &name)
{
    QFile file(QStringLiteral("/etc/shadow"));
    if (!file.open(QIODevice::ReadOnly))
        return false;
    while (!file.atEnd()) {
        const QByteArray line = file.readLine();
        const QList<QByteArray> parts = line.split(':');
        if (parts.size() < 2 || QString::fromLocal8Bit(parts.at(0)) != name)
            continue;
        const QByteArray hash = parts.at(1);
        return hash.isEmpty() || hash.startsWith('!') || hash.startsWith('*');
    }
    return false;
}

// Accounts offered by the login screen's session picker: root (unless its
// password is locked) and every normal user (uid 1000..59999) with a login
// shell, root first. Read fresh from /etc/passwd so the picker always matches
// the running system.
QStringList loginAccounts()
{
    QStringList roots;
    QStringList users;
    setpwent();
    while (struct passwd *pw = getpwent()) {
        const QString name = QString::fromLocal8Bit(pw->pw_name);
        const QString shell = QString::fromLocal8Bit(pw->pw_shell ? pw->pw_shell : "");
        if (pw->pw_uid == 0) {
            if (!accountLocked(name))
                roots.append(name);
            continue;
        }
        if (pw->pw_uid < 1000 || pw->pw_uid >= 60000)
            continue;
        if (shell.endsWith(QLatin1String("nologin")) || shell.endsWith(QLatin1String("false")))
            continue;
        users.append(name);
    }
    endpwent();
    QStringList accounts = roots + users;
    if (accounts.isEmpty())
        accounts.append(QStringLiteral("root"));
    return accounts;
}

// ---------------------------------------------------------------------------
// PAM authentication.
// ---------------------------------------------------------------------------

int pamConversation(int numMsg, const struct pam_message **msg,
                    struct pam_response **resp, void *data)
{
    const QByteArray *password = static_cast<const QByteArray *>(data);
    auto *reply = static_cast<struct pam_response *>(
        calloc(size_t(numMsg), sizeof(struct pam_response)));
    if (!reply)
        return PAM_BUF_ERR;
    for (int i = 0; i < numMsg; ++i) {
        const int style = msg[i]->msg_style;
        if (style == PAM_PROMPT_ECHO_OFF || style == PAM_PROMPT_ECHO_ON) {
            reply[i].resp = strdup(password->constData());
            if (!reply[i].resp) {
                for (int j = 0; j < i; ++j)
                    free(reply[j].resp);
                free(reply);
                return PAM_BUF_ERR;
            }
        }
        reply[i].resp_retcode = 0;
    }
    *resp = reply;
    return PAM_SUCCESS;
}

bool authenticate(const QString &user, const QString &password)
{
    QByteArray pass = password.toUtf8();
    struct pam_conv conv {};
    conv.conv = &pamConversation;
    conv.appdata_ptr = &pass;
    pam_handle_t *pamh = nullptr;
    const QByteArray name = user.toUtf8();
    // XYLDARA PAM service; older YeeYeeOS installations only have
    // /etc/pam.d/yee-login, so fall back to that service name.
    const char *service = QFileInfo::exists(QStringLiteral("/etc/pam.d/xyldara-login"))
                              ? "xyldara-login" : "yee-login";
    int rc = pam_start(service, name.constData(), &conv, &pamh);
    if (rc == PAM_SUCCESS)
        rc = pam_authenticate(pamh, 0);
    if (rc == PAM_SUCCESS)
        rc = pam_acct_mgmt(pamh, 0);
    if (pamh)
        pam_end(pamh, rc);
    pass.fill('\0');
    return rc == PAM_SUCCESS;
}

// ---------------------------------------------------------------------------
// Rendering (QPainter into a wl_shm buffer).
// ---------------------------------------------------------------------------

// Angular geometric X emblem (brushed-titanium X, crimson core); matches
// branding/xyldara-emblem.svg.
static void drawEmblem(QPainter &p, const QRectF &box, const QColor &metal, const QColor &accent)
{
    const auto map = [&box](qreal x, qreal y) {
        return QPointF(box.left() + (x / 64.0) * box.width(),
                       box.top() + (y / 64.0) * box.height());
    };
    p.save();
    p.setPen(Qt::NoPen);
    QPainterPath x;
    x.setFillRule(Qt::OddEvenFill);
    QPolygonF a;
    a << map(8, 8) << map(26, 8) << map(56, 56) << map(38, 56);
    QPolygonF b;
    b << map(56, 8) << map(38, 8) << map(8, 56) << map(26, 56);
    x.addPolygon(a);
    x.addPolygon(b);
    QLinearGradient g(box.topLeft(), box.bottomLeft());
    g.setColorAt(0.0, metal.lighter(125));
    g.setColorAt(0.5, metal);
    g.setColorAt(1.0, metal.darker(120));
    p.setBrush(g);
    p.drawPath(x);
    QPolygonF core;
    core << map(32, 25) << map(39, 32) << map(32, 39) << map(25, 32);
    p.setBrush(accent);
    p.drawPolygon(core);
    p.restore();
}

void drawLockScreen(QImage &img, const State &s, const QDateTime &now, QRectF *fieldRectOut,
                    std::vector<QRectF> *userRectsOut)
{
    const int w = img.width();
    const int h = img.height();
    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::TextAntialiasing, true);

    const QColor cWhite("#F2F4F7");
    const QColor cMetal("#AEB6C2");
    const QColor cDim("#6E7783");
    const QColor cRed("#D62B2B");
    const QColor cRaised("#232830");
    const char *family = "DejaVu Sans";

    // Background gradient.
    QLinearGradient bg(0, 0, 0, h);
    bg.setColorAt(0.0, QColor("#151922"));
    bg.setColorAt(0.55, QColor("#0E1116"));
    bg.setColorAt(1.0, QColor("#0A0B0E"));
    p.fillRect(0, 0, w, h, bg);

    // Red accent glow at the top center.
    QRadialGradient glow(w * 0.5, -h * 0.25, w * 0.62);
    glow.setColorAt(0.0, QColor(214, 43, 43, 70));
    glow.setColorAt(1.0, QColor(214, 43, 43, 0));
    p.fillRect(0, 0, w, h, glow);

    // Fine technical grid.
    p.setPen(QPen(QColor(255, 255, 255, 8), 1));
    for (int i = 1; i < 32; ++i)
        p.drawLine(w * i / 32, 0, w * i / 32, h);
    for (int i = 1; i < 20; ++i)
        p.drawLine(0, h * i / 20, w, h * i / 20);

    // Brand row: Xyldara emblem tile, wordmark, tagline, and mode.
    {
        const QRectF logo(48, 36, 30, 30);
        p.setPen(QPen(QColor("#3A424E"), 1.2));
        p.setBrush(QColor("#1B2027"));
        p.drawRoundedRect(logo, 8, 8);
        drawEmblem(p, QRectF(53, 41, 20, 20), QColor("#C3CAD4"), cRed);

        QFont brand(QString::fromLatin1(family));
        brand.setPixelSize(15);
        brand.setWeight(QFont::DemiBold);
        brand.setLetterSpacing(QFont::AbsoluteSpacing, 1.0);
        p.setFont(brand);
        p.setPen(cWhite);
        p.drawText(QPointF(90, 57), QStringLiteral("XYLDARA OS"));
        QFont tag(QString::fromLatin1(family));
        tag.setPixelSize(9);
        tag.setWeight(QFont::DemiBold);
        tag.setLetterSpacing(QFont::AbsoluteSpacing, 1.4);
        p.setFont(tag);
        p.setPen(cDim);
        p.drawText(QPointF(91, 73), QStringLiteral("BEYOND THE EXPECTED."));
        p.setPen(QPen(QColor("#343B46"), 1));
        p.drawLine(QPointF(214, 43), QPointF(214, 60));
        QFont small(QString::fromLatin1(family));
        small.setPixelSize(12);
        p.setFont(small);
        p.setPen(cDim);
        p.drawText(QPointF(226, 56),
                   s.loginMode ? QStringLiteral("Login") : QStringLiteral("Locked"));
    }

    // Top-right chip.
    {
        QFont small(QString::fromLatin1(family));
        small.setPixelSize(11);
        small.setWeight(QFont::DemiBold);
        p.setFont(small);
        const QString chip = QStringLiteral("Wayland  ·  labwc");
        const int cw = QFontMetrics(small).horizontalAdvance(chip) + 32;
        const QRectF r(w - 48 - cw, 37, cw, 26);
        p.setPen(QPen(QColor("#2C333D"), 1));
        p.setBrush(QColor("#1B2027"));
        p.drawRoundedRect(r, 13, 13);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor("#4CC38A"));
        p.drawEllipse(QPointF(r.left() + 14, r.center().y()), 3, 3);
        p.setPen(cMetal);
        p.drawText(r.adjusted(26, 0, -6, 0), Qt::AlignVCenter | Qt::AlignLeft, chip);
    }

    int y = int(h * 0.17);

    // Clock.
    {
        QFont timeFont(QString::fromLatin1(family));
        timeFont.setPixelSize(88);
        timeFont.setWeight(QFont::Bold);
        p.setFont(timeFont);
        p.setPen(cWhite);
        const QFontMetrics fm(timeFont);
        p.drawText(QRectF(0, y, w, fm.height()), Qt::AlignHCenter | Qt::AlignTop,
                   now.toString(QStringLiteral("HH:mm")));
        y += fm.height() - 10;
    }

    // Date.
    {
        QFont dateFont(QString::fromLatin1(family));
        dateFont.setPixelSize(17);
        p.setFont(dateFont);
        p.setPen(cMetal);
        const QFontMetrics fm(dateFont);
        p.drawText(QRectF(0, y, w, fm.height()), Qt::AlignHCenter | Qt::AlignTop,
                   now.toString(QStringLiteral("dddd, d MMMM yyyy")));
        y += fm.height() + 34;
    }

    // Avatar.
    const qreal avatarSize = 64;
    const QRectF avatarRect((w - avatarSize) / 2.0, y, avatarSize, avatarSize);
    p.setPen(QPen(QColor("#3A424E"), 1.5));
    p.setBrush(cRaised);
    p.drawEllipse(avatarRect);
    {
        QFont af(QString::fromLatin1(family));
        af.setPixelSize(24);
        af.setWeight(QFont::Bold);
        p.setFont(af);
        p.setPen(cWhite);
        const QString initial = s.user.isEmpty() ? QStringLiteral("?")
                                                 : s.user.left(1).toUpper();
        p.drawText(avatarRect, Qt::AlignCenter, initial);
    }
    y += int(avatarSize) + 22;

    // User name on the lock screen. On the login screen the session picker
    // (one chip per account) takes its place: the selected chip is red with
    // white text, the other chips are raised grey. The avatar above shows the
    // initial of the selected account.
    if (!s.loginMode) {
        QFont userFont(QString::fromLatin1(family));
        userFont.setPixelSize(16);
        userFont.setWeight(QFont::DemiBold);
        p.setFont(userFont);
        p.setPen(cWhite);
        const QFontMetrics fm(userFont);
        p.drawText(QRectF(0, y, w, fm.height()), Qt::AlignHCenter, s.user);
        y += fm.height() + 16;
    } else {
        QFont chipFont(QString::fromLatin1(family));
        chipFont.setPixelSize(14);
        chipFont.setWeight(QFont::DemiBold);
        const QFontMetrics cfm(chipFont);
        const qreal chipH = 34;
        const qreal pad = 18;
        const qreal gap = 10;
        qreal total = gap * std::max<int>(0, int(s.accounts.size()) - 1);
        for (const QString &name : s.accounts)
            total += cfm.horizontalAdvance(name) + 2 * pad;
        qreal x = (w - total) / 2.0;
        p.setFont(chipFont);
        for (int i = 0; i < int(s.accounts.size()); ++i) {
            const QString &name = s.accounts.at(i);
            const qreal cw = cfm.horizontalAdvance(name) + 2 * pad;
            const QRectF chip(x, y, cw, chipH);
            if (userRectsOut)
                userRectsOut->push_back(chip);
            const bool selected = (i == s.selectedUser);
            p.setPen(QPen(selected ? QColor("#F05A5A") : QColor("#3A424E"), 1.5));
            p.setBrush(selected ? cRed : cRaised);
            p.drawRoundedRect(chip, chipH / 2.0, chipH / 2.0);
            p.setPen(selected ? QColor("#FFFFFF") : cMetal);
            p.drawText(chip, Qt::AlignCenter, name);
            x += cw + gap;
        }
        y += int(chipH) + 18;
    }

    // Password field.
    const qreal fieldW = 360;
    const qreal fieldH = 54;
    const QRectF field((w - fieldW) / 2.0, y, fieldW, fieldH);
    if (fieldRectOut)
        *fieldRectOut = field;
    const bool hasError = !s.error.isEmpty();
    const QColor fieldBorder = hasError ? cRed
                             : (s.fieldFocused ? QColor("#D62B2B") : QColor("#3A424E"));
    p.setPen(QPen(fieldBorder, 1.5));
    p.setBrush(hasError ? QColor("#1C1114") : QColor("#12161C"));
    p.drawRoundedRect(field, 12, 12);
    {
        QFont fieldFont(QString::fromLatin1(family));
        fieldFont.setPixelSize(15);
        p.setFont(fieldFont);
        if (s.password.isEmpty()) {
            p.setPen(cDim);
            p.drawText(field.adjusted(22, 0, -22, 0), Qt::AlignVCenter | Qt::AlignLeft,
                       QStringLiteral("Password"));
        } else {
            const int count = int(std::min<qsizetype>(s.password.size(), 18));
            const qreal spacing = 16.0;
            const qreal total = (count - 1) * spacing;
            const qreal startX = field.center().x() - total / 2.0;
            p.setPen(Qt::NoPen);
            p.setBrush(cWhite);
            for (int i = 0; i < count; ++i)
                p.drawEllipse(QPointF(startX + i * spacing, field.center().y()), 5.0, 5.0);
            if (s.fieldFocused && s.caretOn) {
                p.setPen(QPen(cWhite, 2));
                const qreal caretX = startX + total + 15.0;
                p.drawLine(QPointF(caretX, field.center().y() - 11),
                           QPointF(caretX, field.center().y() + 11));
            }
        }
    }
    y += int(fieldH) + 16;

    // Hint or error.
    {
        QFont hint(QString::fromLatin1(family));
        hint.setPixelSize(12);
        p.setFont(hint);
        const QFontMetrics fm(hint);
        if (!s.error.isEmpty()) {
            p.setPen(QColor("#F05A5A"));
            p.drawText(QRectF(0, y, w, fm.height()), Qt::AlignHCenter, s.error);
        } else {
            p.setPen(cDim);
            p.drawText(QRectF(0, y, w, fm.height()), Qt::AlignHCenter,
                       s.loginMode
                           ? QStringLiteral("Click a user or use Left/Right  ·  Enter confirms  ·  Esc clears")
                           : QStringLiteral("Enter the password to unlock  ·  Enter confirms  ·  Esc clears"));
        }
        y += fm.height() + 16;
    }

    // Image hint on the login screen only (not on the lock screen). The live
    // ISO names the live image and its preview accounts; an installed system
    // has a real account made by the installer, so it shows no preview
    // credentials.
    if (s.loginMode) {
        QFont hint(QString::fromLatin1(family));
        hint.setPixelSize(11);
        hint.setWeight(QFont::DemiBold);
        p.setFont(hint);
        const QString text = s.installed
            ? QStringLiteral("Installed system  ·  sign in with your account")
            : QStringLiteral("Developer preview live image  ·  root: xyldara  ·  xyldara: xyldarauser");
        const int tw = QFontMetrics(hint).horizontalAdvance(text) + 30;
        const QRectF r((w - tw) / 2.0, y, tw, 28);
        p.setPen(QPen(QColor("#343B46"), 1));
        p.setBrush(QColor("#151920"));
        p.drawRoundedRect(r, 14, 14);
        p.setPen(cMetal);
        p.drawText(r, Qt::AlignCenter, text);
    }

    // Footer.
    {
        QFont foot(QString::fromLatin1(family));
        foot.setPixelSize(11);
        p.setFont(foot);
        p.setPen(cDim);
        const QFontMetrics fm(foot);
        const QString text = QStringLiteral(
            "XYLDARA OS 0.7.0 Developer Preview  ·  PAM sign-in  ·  ext-session-lock");
        p.drawText(QRectF(0, h - 44, w, fm.height()), Qt::AlignHCenter, text);
    }
    p.end();
}

// ---------------------------------------------------------------------------
// Wayland callbacks.
// ---------------------------------------------------------------------------

void bufferRelease(void *data, wl_buffer *)
{
    auto *b = static_cast<ShmBuffer *>(data);
    if (b->buffer)
        wl_buffer_destroy(b->buffer);
    if (b->data && b->data != MAP_FAILED)
        munmap(b->data, b->size);
    delete b;
}

const wl_buffer_listener bufferListener = {bufferRelease};

void lockSurfaceConfigure(void *data, ext_session_lock_surface_v1 *surface,
                          uint32_t serial, uint32_t width, uint32_t height)
{
    auto *out = static_cast<Output *>(data);
    ext_session_lock_surface_v1_ack_configure(surface, serial);
    out->width = int(width);
    out->height = int(height);
    out->configured = true;
    if (g_state)
        g_state->dirty = true;
}

const ext_session_lock_surface_v1_listener lockSurfaceListener = {lockSurfaceConfigure};

void outputGeometry(void *, wl_output *, int32_t, int32_t, int32_t, int32_t, int32_t,
                    const char *, const char *, int32_t)
{
}

void outputMode(void *data, wl_output *, uint32_t flags, int32_t width, int32_t height,
                int32_t)
{
    auto *out = static_cast<Output *>(data);
    if ((flags & WL_OUTPUT_MODE_CURRENT) && width > 0 && height > 0) {
        out->modeWidth = width;
        out->modeHeight = height;
    }
}

void outputDone(void *, wl_output *)
{
}

void outputScale(void *, wl_output *, int32_t)
{
}

const wl_output_listener outputListener = {outputGeometry, outputMode, outputDone,
                                           outputScale, nullptr, nullptr};

ShmBuffer *createShmBuffer(State *s, int width, int height)
{
    if (!s->shm || width <= 0 || height <= 0)
        return nullptr;
    const int stride = width * 4;
    const size_t size = size_t(stride) * size_t(height);
    const int fd = memfd_create("xyldara-lockscreen", MFD_CLOEXEC);
    if (fd < 0)
        return nullptr;
    if (ftruncate(fd, off_t(size)) < 0) {
        close(fd);
        return nullptr;
    }
    void *data = mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (data == MAP_FAILED) {
        close(fd);
        return nullptr;
    }
    wl_shm_pool *pool = wl_shm_create_pool(s->shm, fd, int32_t(size));
    wl_buffer *buffer = wl_shm_pool_create_buffer(pool, 0, width, height, stride,
                                                  WL_SHM_FORMAT_ARGB8888);
    wl_shm_pool_destroy(pool);
    close(fd);
    auto *b = new ShmBuffer;
    b->buffer = buffer;
    b->data = data;
    b->size = size;
    wl_buffer_add_listener(buffer, &bufferListener, b);
    return b;
}

void renderOutput(State *s, Output *out)
{
    if (!out->surface || !out->configured || out->width <= 0 || out->height <= 0)
        return;
    ShmBuffer *b = createShmBuffer(s, out->width, out->height);
    if (!b)
        return;
    QImage img(static_cast<uchar *>(b->data), out->width, out->height, out->width * 4,
               QImage::Format_ARGB32_Premultiplied);
    img.fill(QColor("#0B0C0E"));
    QRectF fieldRect;
    out->userRects.clear();
    drawLockScreen(img, *s, QDateTime::currentDateTime(), &fieldRect, &out->userRects);
    out->fieldRect = fieldRect;
    wl_surface_attach(out->surface, b->buffer, 0, 0);
    if (s->compositorVersion >= 4)
        wl_surface_damage_buffer(out->surface, 0, 0, out->width, out->height);
    else
        wl_surface_damage(out->surface, 0, 0, out->width, out->height);
    wl_surface_commit(out->surface);
}

void createLockSurfaceForOutput(State *s, Output *out)
{
    if (!s->lock || !s->compositor || out->lockSurface)
        return;
    out->surface = wl_compositor_create_surface(s->compositor);
    out->lockSurface = ext_session_lock_v1_get_lock_surface(s->lock, out->surface, out->output);
    ext_session_lock_surface_v1_add_listener(out->lockSurface, &lockSurfaceListener, out);
}

void unlockAndExit(State *s)
{
    if (s->lock && s->locked) {
        ext_session_lock_v1_unlock_and_destroy(s->lock);
        s->lock = nullptr;
    } else if (s->lock) {
        ext_session_lock_v1_destroy(s->lock);
        s->lock = nullptr;
    }
    s->done = true;
}

void submitPassword(State *s)
{
    if (s->done || !s->locked)
        return;
    if (s->password.isEmpty()) {
        s->error = QStringLiteral("Enter the password to continue.");
        s->dirty = true;
        return;
    }
    const bool ok = authenticate(s->user, s->password);
    const QByteArray user = s->user.toUtf8();
    if (ok) {
        if (s->loginMode) {
            if (!s->resultPath.isEmpty()) {
                QFile result(s->resultPath);
                if (result.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
                    result.write("ok\nuser=" + user + "\n");
                    result.close();
                }
            }
            logLine("XYLDARA_LOGIN_SUCCESS version=" + QByteArray(kVersion)
                    + " mode=login compositor=labwc user=" + user);
        } else {
            logLine("XYLDARA_LOCK_UNLOCKED version=" + QByteArray(kVersion)
                    + " mode=lock user=" + user);
        }
        s->password.clear();
        unlockAndExit(s);
    } else {
        logLine(QByteArray(s->loginMode ? "XYLDARA_LOGIN_FAILED" : "XYLDARA_LOCK_FAILED")
                + " version=" + QByteArray(kVersion)
                + (s->loginMode ? " mode=login user=" : " mode=lock user=") + user);
        s->password.clear();
        s->error = QStringLiteral("Incorrect password. Try again.");
        s->dirty = true;
    }
}

// Pick an account in the login screen's session picker. A new account clears
// any typed password and the error message; the avatar initial, the PAM
// user name and the result file all follow the selected account.
void selectUser(State *s, int index)
{
    if (index < 0 || index >= int(s->accounts.size()) || index == s->selectedUser)
        return;
    s->selectedUser = index;
    s->user = s->accounts.at(index);
    s->password.clear();
    s->error.clear();
    s->caretOn = true;
    s->dirty = true;
}

void keyboardKeymap(void *data, wl_keyboard *, uint32_t format, int32_t fd, uint32_t size)
{
    auto *s = static_cast<State *>(data);
    if (format == WL_KEYBOARD_KEYMAP_FORMAT_XKB_V1 && size > 0) {
        void *map = mmap(nullptr, size, PROT_READ, MAP_PRIVATE, fd, 0);
        if (map != MAP_FAILED) {
            xkb_keymap *keymap = xkb_keymap_new_from_string(
                s->xkbContext, static_cast<const char *>(map),
                XKB_KEYMAP_FORMAT_TEXT_V1, XKB_KEYMAP_COMPILE_NO_FLAGS);
            munmap(map, size);
            if (keymap) {
                xkb_keymap_unref(s->xkbKeymap);
                xkb_state_unref(s->xkbState);
                s->xkbKeymap = keymap;
                s->xkbState = xkb_state_new(keymap);
            }
        }
    }
    close(fd);
}

void keyboardKey(void *data, wl_keyboard *, uint32_t, uint32_t, uint32_t key, uint32_t keyState)
{
    auto *s = static_cast<State *>(data);
    if (keyState != WL_KEYBOARD_KEY_STATE_PRESSED || s->done || !s->xkbState)
        return;
    const xkb_keysym_t sym = xkb_state_key_get_one_sym(s->xkbState, key + 8);
    // Session picker: Left/Right switch the account even while the password
    // field is not focused, so the login screen works with the keyboard alone.
    if (s->loginMode && s->accounts.size() > 1
        && (sym == XKB_KEY_Left || sym == XKB_KEY_Right)) {
        const int n = int(s->accounts.size());
        selectUser(s, (s->selectedUser + (sym == XKB_KEY_Right ? 1 : n - 1)) % n);
        return;
    }
    if (sym == XKB_KEY_Escape) {
        if (!s->password.isEmpty() || !s->error.isEmpty()) {
            s->password.clear();
            s->error.clear();
            s->dirty = true;
        }
        return;
    }
    // Typing is accepted only while the password field has pointer focus.
    if (!s->fieldFocused)
        return;
    if (sym == XKB_KEY_Return || sym == XKB_KEY_KP_Enter) {
        submitPassword(s);
        return;
    }
    if (sym == XKB_KEY_BackSpace) {
        if (!s->password.isEmpty()) {
            s->password.chop(1);
            s->error.clear();
            s->dirty = true;
        }
        return;
    }
    char buffer[16];
    const int n = xkb_state_key_get_utf8(s->xkbState, key + 8, buffer, sizeof(buffer));
    if (n <= 0)
        return;
    const QString text = QString::fromUtf8(buffer, n);
    if (text.isEmpty())
        return;
    const QChar ch = text.at(0);
    if (ch.unicode() < 0x20 || ch.unicode() == 0x7f)
        return;
    if (s->password.size() >= 64)
        return;
    s->password.append(text);
    s->error.clear();
    s->dirty = true;
}

void keyboardModifiers(void *data, wl_keyboard *, uint32_t, uint32_t depressed,
                       uint32_t latched, uint32_t locked, uint32_t group)
{
    auto *s = static_cast<State *>(data);
    if (s->xkbState)
        xkb_state_update_mask(s->xkbState, depressed, latched, locked, 0, 0, group);
}

void keyboardEnter(void *, wl_keyboard *, uint32_t, wl_surface *, wl_array *)
{
}

void keyboardLeave(void *, wl_keyboard *, uint32_t, wl_surface *)
{
}

void keyboardRepeatInfo(void *, wl_keyboard *, int32_t, int32_t)
{
}

const wl_keyboard_listener keyboardListener = {keyboardKeymap, keyboardEnter, keyboardLeave,
                                                keyboardKey, keyboardModifiers,
                                                keyboardRepeatInfo};

void pointerEnter(void *data, wl_pointer *, uint32_t, wl_surface *surface, wl_fixed_t sx,
                  wl_fixed_t sy)
{
    auto *s = static_cast<State *>(data);
    s->pointerOutput = nullptr;
    for (Output *out : s->outputs) {
        if (out->surface == surface) {
            s->pointerOutput = out;
            break;
        }
    }
    s->pointerX = wl_fixed_to_double(sx);
    s->pointerY = wl_fixed_to_double(sy);
}

void pointerLeave(void *data, wl_pointer *, uint32_t, wl_surface *)
{
    auto *s = static_cast<State *>(data);
    s->pointerOutput = nullptr;
}

void pointerMotion(void *data, wl_pointer *, uint32_t, wl_fixed_t sx, wl_fixed_t sy)
{
    auto *s = static_cast<State *>(data);
    s->pointerX = wl_fixed_to_double(sx);
    s->pointerY = wl_fixed_to_double(sy);
}

void pointerButton(void *data, wl_pointer *, uint32_t, uint32_t, uint32_t button, uint32_t state)
{
    auto *s = static_cast<State *>(data);
    if (button != BTN_LEFT || state != WL_POINTER_BUTTON_STATE_PRESSED || s->done)
        return;
    Output *out = s->pointerOutput;
    if (!out || out->fieldRect.isEmpty())
        return;
    // Login screen session picker: a click on a user chip selects that
    // account and puts the keyboard focus on its password field.
    if (s->loginMode) {
        for (size_t i = 0; i < out->userRects.size() && int(i) < s->accounts.size(); ++i) {
            if (out->userRects[i].contains(s->pointerX, s->pointerY)) {
                selectUser(s, int(i));
                s->fieldFocused = true;
                s->caretOn = true;
                s->dirty = true;
                return;
            }
        }
    }
    const bool onField = out->fieldRect.contains(s->pointerX, s->pointerY);
    if (onField == s->fieldFocused && !onField)
        return;  // click outside while already unfocused: nothing changes
    s->fieldFocused = onField;
    if (onField)
        s->caretOn = true;  // show the caret again at once
    s->dirty = true;
}

void pointerAxis(void *, wl_pointer *, uint32_t, uint32_t, wl_fixed_t)
{
}

const wl_pointer_listener pointerListener = {pointerEnter, pointerLeave, pointerMotion,
                                             pointerButton, pointerAxis};

void seatCapabilities(void *data, wl_seat *seat, uint32_t caps)
{
    auto *s = static_cast<State *>(data);
    const bool hasKeyboard = (caps & WL_SEAT_CAPABILITY_KEYBOARD) != 0;
    if (hasKeyboard && !s->keyboard) {
        s->keyboard = wl_seat_get_keyboard(seat);
        wl_keyboard_add_listener(s->keyboard, &keyboardListener, s);
    } else if (!hasKeyboard && s->keyboard) {
        wl_keyboard_release(s->keyboard);
        s->keyboard = nullptr;
    }
    const bool hasPointer = (caps & WL_SEAT_CAPABILITY_POINTER) != 0;
    if (hasPointer && !s->pointer) {
        s->pointer = wl_seat_get_pointer(seat);
        wl_pointer_add_listener(s->pointer, &pointerListener, s);
    } else if (!hasPointer && s->pointer) {
        wl_pointer_release(s->pointer);
        s->pointer = nullptr;
        s->pointerOutput = nullptr;
    }
}

void seatName(void *, wl_seat *, const char *)
{
}

const wl_seat_listener seatListener = {seatCapabilities, seatName};

void lockLocked(void *data, ext_session_lock_v1 *)
{
    auto *s = static_cast<State *>(data);
    s->locked = true;
    for (Output *out : s->outputs)
        createLockSurfaceForOutput(s, out);
    s->dirty = true;
}

void lockFinished(void *data, ext_session_lock_v1 *)
{
    auto *s = static_cast<State *>(data);
    if (s->locked) {
        // The compositor ended the lock (for example during shutdown).
        // The protocol requires unlock_and_destroy after the locked event.
        if (s->lock) {
            ext_session_lock_v1_unlock_and_destroy(s->lock);
            s->lock = nullptr;
        }
        s->done = true;
        return;
    }
    s->lockFailed = true;
    s->exitCode = 2;
    s->done = true;
}

const ext_session_lock_v1_listener lockListener = {lockLocked, lockFinished};

void registryGlobal(void *data, wl_registry *registry, uint32_t name, const char *interface,
                    uint32_t version)
{
    auto *s = static_cast<State *>(data);
    if (std::strcmp(interface, wl_compositor_interface.name) == 0) {
        s->compositorVersion = std::min(version, 4u);
        s->compositor = static_cast<wl_compositor *>(
            wl_registry_bind(registry, name, &wl_compositor_interface, s->compositorVersion));
    } else if (std::strcmp(interface, wl_shm_interface.name) == 0) {
        s->shm = static_cast<wl_shm *>(wl_registry_bind(registry, name, &wl_shm_interface, 1));
    } else if (std::strcmp(interface, wl_seat_interface.name) == 0) {
        s->seat = static_cast<wl_seat *>(
            wl_registry_bind(registry, name, &wl_seat_interface, std::min(version, 4u)));
        wl_seat_add_listener(s->seat, &seatListener, s);
    } else if (std::strcmp(interface, wl_output_interface.name) == 0) {
        auto *out = new Output;
        out->globalName = name;
        out->output = static_cast<wl_output *>(
            wl_registry_bind(registry, name, &wl_output_interface, std::min(version, 3u)));
        wl_output_add_listener(out->output, &outputListener, out);
        s->outputs.push_back(out);
        if (s->locked)
            createLockSurfaceForOutput(s, out);
    } else if (std::strcmp(interface, ext_session_lock_manager_v1_interface.name) == 0) {
        s->lockManager = static_cast<ext_session_lock_manager_v1 *>(wl_registry_bind(
            registry, name, &ext_session_lock_manager_v1_interface, 1));
    }
}

void registryGlobalRemove(void *data, wl_registry *, uint32_t name)
{
    auto *s = static_cast<State *>(data);
    for (auto it = s->outputs.begin(); it != s->outputs.end(); ++it) {
        Output *out = *it;
        if (out->globalName != name)
            continue;
        if (out->lockSurface) {
            ext_session_lock_surface_v1_destroy(out->lockSurface);
            out->lockSurface = nullptr;
        }
        if (out->surface) {
            wl_surface_destroy(out->surface);
            out->surface = nullptr;
        }
        if (out->output) {
            wl_output_destroy(out->output);
            out->output = nullptr;
        }
        delete out;
        s->outputs.erase(it);
        s->dirty = true;
        break;
    }
}

const wl_registry_listener registryListener = {registryGlobal, registryGlobalRemove};

void cleanup(State *s)
{
    for (Output *out : s->outputs) {
        if (out->lockSurface)
            ext_session_lock_surface_v1_destroy(out->lockSurface);
        if (out->surface)
            wl_surface_destroy(out->surface);
        if (out->output)
            wl_output_destroy(out->output);
        delete out;
    }
    s->outputs.clear();
    s->pointerOutput = nullptr;
    if (s->pointer)
        wl_pointer_release(s->pointer);
    if (s->lockManager)
        ext_session_lock_manager_v1_destroy(s->lockManager);
    if (s->registry)
        wl_registry_destroy(s->registry);
    if (s->shm)
        wl_shm_destroy(s->shm);
    if (s->compositor)
        wl_compositor_destroy(s->compositor);
    if (s->xkbState)
        xkb_state_unref(s->xkbState);
    if (s->xkbKeymap)
        xkb_keymap_unref(s->xkbKeymap);
    if (s->xkbContext)
        xkb_context_unref(s->xkbContext);
}

void printUsage()
{
    std::printf("Usage: xyldara-lockscreen [--login] [--result PATH]\n"
                "  (no options)   lock the running XYLDARA OS session\n"
                "  --login        show the XYLDARA OS login screen with the account\n"
                "                 picker and exit 0 after sign-in\n");
}

} // namespace

int main(int argc, char **argv)
{
    State st;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--login") == 0) {
            st.loginMode = true;
        } else if (std::strcmp(argv[i], "--result") == 0 && i + 1 < argc) {
            st.resultPath = QString::fromLocal8Bit(argv[++i]);
        } else if (std::strcmp(argv[i], "--help") == 0) {
            printUsage();
            return 0;
        } else {
            std::fprintf(stderr, "xyldara-lockscreen: unknown option %s\n", argv[i]);
            printUsage();
            return 64;
        }
    }
    if (st.loginMode && st.resultPath.isEmpty()) {
        st.resultPath = QString::fromLocal8Bit(qgetenv("XYLDARA_LOGIN_RESULT"));
        if (st.resultPath.isEmpty())
            st.resultPath = QString::fromLocal8Bit(qgetenv("YEE_LOGIN_RESULT")); // legacy name
        if (st.resultPath.isEmpty())
            st.resultPath = QStringLiteral("/run/xyldara-login/result");
    }

    // The lock screen draws with QPainter; the Qt offscreen platform keeps
    // Qt from opening a second Wayland connection.
    qputenv("QT_QPA_PLATFORM", "offscreen");
    QGuiApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("xyldara-lockscreen"));
    app.setApplicationVersion(QString::fromLatin1(kVersion));

    struct passwd *pw = getpwuid(getuid());
    st.user = pw ? QString::fromLocal8Bit(pw->pw_name) : QString::number(getuid());
    // The installer writes /etc/xyldara/install.json to the target root; the
    // live ISO has no such file. xyldara-welcome uses the same marker.
    st.installed = QFileInfo::exists(QStringLiteral("/etc/xyldara/install.json"));
    if (st.loginMode) {
        st.accounts = loginAccounts();
        const int current = st.accounts.indexOf(st.user);
        st.selectedUser = current >= 0 ? current : 0;
        st.user = st.accounts.at(st.selectedUser);
    }
    st.xkbContext = xkb_context_new(XKB_CONTEXT_NO_FLAGS);
    g_state = &st;

    const QByteArray mode = st.loginMode ? QByteArrayLiteral("login") : QByteArrayLiteral("lock");

    st.display = wl_display_connect(nullptr);
    if (!st.display) {
        logLine("XYLDARA_LOGIN_ERROR version=" + QByteArray(kVersion) + " mode=" + mode
                + " reason=no-wayland-display");
        return 3;
    }
    st.registry = wl_display_get_registry(st.display);
    wl_registry_add_listener(st.registry, &registryListener, &st);
    if (wl_display_roundtrip(st.display) < 0) {
        logLine("XYLDARA_LOGIN_ERROR version=" + QByteArray(kVersion) + " mode=" + mode
                + " reason=wayland-registry-failed");
        wl_display_disconnect(st.display);
        cleanup(&st);
        return 3;
    }
    // Second roundtrip: output modes and the seat/keyboard keymap.
    wl_display_roundtrip(st.display);
    if (!st.compositor || !st.shm || !st.lockManager) {
        logLine("XYLDARA_LOGIN_ERROR version=" + QByteArray(kVersion) + " mode=" + mode
                + " reason=missing-globals");
        wl_display_disconnect(st.display);
        cleanup(&st);
        return 3;
    }

    st.lock = ext_session_lock_manager_v1_lock(st.lockManager);
    ext_session_lock_v1_add_listener(st.lock, &lockListener, &st);

    int lastMinute = -1;
    bool lastBlink = true;
    while (!st.done) {
        while (wl_display_prepare_read(st.display) != 0) {
            if (wl_display_dispatch_pending(st.display) < 0) {
                st.done = true;
                break;
            }
        }
        if (st.done)
            break;
        wl_display_flush(st.display);

        struct pollfd pfd {};
        pfd.fd = wl_display_get_fd(st.display);
        pfd.events = POLLIN;
        const int pr = poll(&pfd, 1, 250);
        if (pr < 0 && errno != EINTR) {
            st.done = true;
            break;
        }
        if (pr > 0 && (pfd.revents & POLLIN)) {
            if (wl_display_read_events(st.display) < 0) {
                st.done = true;
                break;
            }
        } else {
            wl_display_cancel_read(st.display);
        }
        if (wl_display_dispatch_pending(st.display) < 0 || wl_display_get_error(st.display)) {
            st.done = true;
            break;
        }
        if (st.done)
            break;

        // Clock and caret animation.
        const QDateTime now = QDateTime::currentDateTime();
        const int minute = int(now.toSecsSinceEpoch() / 60);
        const bool blink = ((now.toMSecsSinceEpoch() / 500) % 2) == 0;
        if (st.locked && (minute != lastMinute || blink != lastBlink)) {
            const bool minuteChanged = minute != lastMinute;
            lastMinute = minute;
            lastBlink = blink;
            st.caretOn = blink;
            // Redraw for the clock every minute, and for the caret only while
            // the field is focused (the caret is hidden otherwise).
            if (minuteChanged || st.fieldFocused)
                st.dirty = true;
        }
        if (st.dirty && st.locked) {
            for (Output *out : st.outputs)
                renderOutput(&st, out);
            st.dirty = false;
            if (!st.readyLogged && !st.outputs.empty()) {
                bool allConfigured = true;
                for (Output *out : st.outputs)
                    if (!out->configured)
                        allConfigured = false;
                if (allConfigured) {
                    st.readyLogged = true;
                    const QByteArray user = st.user.toUtf8();
                    if (st.loginMode) {
                        logLine("XYLDARA_LOGIN_READY version=" + QByteArray(kVersion)
                                + " mode=login compositor=labwc user=" + user
                                + " accounts=" + st.accounts.join(QLatin1Char(',')).toLatin1()
                                + " image=" + (st.installed ? "installed" : "live"));
                    } else {
                        logLine("XYLDARA_LOCK_ACTIVE version=" + QByteArray(kVersion)
                                + " mode=lock compositor=labwc user=" + user);
                    }
                }
            }
        }
    }

    if (st.display) {
        wl_display_flush(st.display);
        if (st.exitCode == 0 && !st.lockFailed)
            wl_display_roundtrip(st.display);
    }
    cleanup(&st);
    if (st.display)
        wl_display_disconnect(st.display);
    if (st.lockFailed) {
        logLine(QByteArray(st.loginMode ? "XYLDARA_LOGIN_ERROR" : "XYLDARA_LOCK_ERROR")
                + " version=" + QByteArray(kVersion) + " mode=" + mode
                + " reason=lock-refused");
        return 2;
    }
    return st.exitCode;
}
