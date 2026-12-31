// SPDX-License-Identifier: LicenseRef-XyldaraOS-Proprietary
// Built-in pages for the Xyldara Browser custom xyldara:// scheme. Kept in a
// separate header so Qt's moc does not have to parse the raw string templates.
#ifndef XYLDARA_BROWSER_PAGES_H
#define XYLDARA_BROWSER_PAGES_H

#include <QByteArray>
#include <QString>
#include <QStringList>
#include <QtWebEngineCore/qtwebenginecoreglobal.h>

namespace {

const char *kPageVersion = "0.1.0";

QString pageCss()
{
    return QStringLiteral(R"CSS(
html,body{margin:0;background:#101317;color:#F2F4F7;font-family:"DejaVu Sans",sans-serif}
.bar{height:8px;background:#D62B2B}
.bar.blue{background:#3B82F6}
.bar.amber{background:#F59E0B}
.wrap{padding:34px 44px}
h1{margin:0 0 8px;font-size:30px;font-weight:600;letter-spacing:.3px}
h2{margin:26px 0 8px;font-size:16px;font-weight:600;color:#F2F4F7}
p{margin:0 0 14px;color:#AEB6C2;font-size:14px;line-height:1.45}
.sub{margin:0 0 22px}
.badge{display:inline-block;background:#4CC38A;color:#0D1F17;font-weight:700;font-size:14px;padding:10px 18px;border-radius:8px;margin:0 0 26px}
.card{display:block;width:540px;background:#171A1F;border:1px solid #232830;border-radius:12px;padding:16px 20px;margin:0 0 12px;text-decoration:none;color:#F2F4F7}
.card .t{font-size:16px;font-weight:600;margin-bottom:4px}
.card .d{font-size:12px;color:#AEB6C2}
.card:hover{border-color:#D62B2B}
.stat{display:inline-block;background:#171A1F;border:1px solid #232830;border-radius:12px;padding:14px 22px;margin:0 0 10px}
.stat .num{font-size:34px;font-weight:700;color:#4CC38A;line-height:1.1}
.stat .lbl{font-size:12px;color:#AEB6C2}
ul{margin:0 0 14px;padding-left:20px;color:#AEB6C2;font-size:13px;line-height:1.6}
a{color:#F2F4F7}
a:hover{color:#F05A5A}
.foot{margin-top:22px;color:#6E7783;font-size:12px}
.facts{width:640px;border-collapse:collapse;margin:0 0 12px}
.facts td{padding:9px 12px;border-bottom:1px solid #232830;font-size:13px}
.facts td.k{color:#6E7783;width:180px}
)CSS");
}

QByteArray pageHtml(const QString &host, int blocked, const QString &listPath,
                    const QStringList &domains)
{
    const QString css = pageCss();
    const QString path = listPath.toHtmlEscaped();
    if (host == QLatin1String("start")) {
        const QString html = QStringLiteral(R"HTML(<!doctype html>
<html><head><meta charset="utf-8"><title>Xyldara Start</title><style>@@CSS@@</style></head>
<body><div class="bar"></div><div class="wrap">
<h1>Xyldara Start</h1>
<p class="sub">Private start page - no history saved - tracker requests blocked</p>
<div class="badge">Private session ready</div>
<a class="card" href="xyldara://privacy"><div class="t">Privacy dashboard</div><div class="d">Blocked requests and the tracker blocklist.</div></a>
<a class="card" href="xyldara://about"><div class="t">About Xyldara Browser</div><div class="d">Version, engine, and profile facts.</div></a>
<div class="foot">Enter a web address in the bar above to open a page.</div>
</div></body></html>
)HTML");
        QString out = html;
        out.replace(QStringLiteral("@@CSS@@"), css);
        return out.toUtf8();
    }
    if (host == QLatin1String("privacy")) {
        QString items;
        for (const QString &d : domains)
            items += QStringLiteral("<li>%1</li>").arg(d.toHtmlEscaped());
        if (items.isEmpty())
            items = QStringLiteral("<li>(blocklist is empty)</li>");
        const QString html = QStringLiteral(R"HTML(<!doctype html>
<html><head><meta charset="utf-8"><title>Privacy Dashboard</title><style>@@CSS@@</style></head>
<body><div class="bar blue"></div><div class="wrap">
<h1>Privacy dashboard</h1>
<p class="sub">Private profile: off-the-record (no history, cookies, or cache saved to disk).</p>
<div class="stat"><div class="num">@@BLOCKED@@</div><div class="lbl">requests blocked this session</div></div>
<h2>Tracker blocklist</h2>
<p>@@PATH@@ (@@COUNT@@ domains). A listed domain and all of its subdomains are blocked before a connection opens.</p>
<ul>@@ITEMS@@</ul>
<h2>Privacy facts</h2>
<ul>
<li>Profile: private, off-the-record. Nothing is written to disk.</li>
<li>Blocked requests: http, https, ws, and wss requests to listed tracker domains.</li>
<li>Address bar: only http, https, and xyldara:// addresses open.</li>
</ul>
<p><a href="xyldara://start">Back to Xyldara Start</a></p>
</div></body></html>
)HTML");
        QString out = html;
        out.replace(QStringLiteral("@@CSS@@"), css);
        out.replace(QStringLiteral("@@BLOCKED@@"), QString::number(blocked));
        out.replace(QStringLiteral("@@PATH@@"), path);
        out.replace(QStringLiteral("@@COUNT@@"), QString::number(domains.size()));
        out.replace(QStringLiteral("@@ITEMS@@"), items);
        return out.toUtf8();
    }
    if (host == QLatin1String("about")) {
        const QString html = QStringLiteral(R"HTML(<!doctype html>
<html><head><meta charset="utf-8"><title>About Xyldara Browser</title><style>@@CSS@@</style></head>
<body><div class="bar amber"></div><div class="wrap">
<h1>About Xyldara Browser</h1>
<p class="sub">A private browser for XYLDARA OS, built on Qt WebEngine.</p>
<table class="facts">
<tr><td class="k">Version</td><td>@@VERSION@@</td></tr>
<tr><td class="k">Engine</td><td>Qt WebEngine @@ENGINE@@ (Chromium @@CHROMIUM@@)</td></tr>
<tr><td class="k">Profile</td><td>Private (off-the-record)</td></tr>
<tr><td class="k">Start page</td><td>xyldara://start</td></tr>
<tr><td class="k">Blocklist</td><td>@@PATH@@ (@@COUNT@@ domains)</td></tr>
<tr><td class="k">Blocked this session</td><td>@@BLOCKED@@</td></tr>
</table>
<p>Developed by YeeYeeDevelopment for XYLDARA OS. No telemetry, no accounts, no saved history.</p>
<p><a href="xyldara://start">Back to Xyldara Start</a></p>
</div></body></html>
)HTML");
        QString out = html;
        out.replace(QStringLiteral("@@CSS@@"), css);
        out.replace(QStringLiteral("@@VERSION@@"), QString::fromLatin1(kPageVersion));
        out.replace(QStringLiteral("@@ENGINE@@"), QString::fromLatin1(qWebEngineVersion()).toHtmlEscaped());
        out.replace(QStringLiteral("@@CHROMIUM@@"), QString::fromLatin1(qWebEngineChromiumVersion()).toHtmlEscaped());
        out.replace(QStringLiteral("@@PATH@@"), path);
        out.replace(QStringLiteral("@@COUNT@@"), QString::number(domains.size()));
        out.replace(QStringLiteral("@@BLOCKED@@"), QString::number(blocked));
        return out.toUtf8();
    }
    const QString html = QStringLiteral(R"HTML(<!doctype html>
<html><head><meta charset="utf-8"><title>Page not found</title><style>@@CSS@@</style></head>
<body><div class="bar amber"></div><div class="wrap">
<h1>Page not found</h1>
<p class="sub">This xyldara:// address does not exist.</p>
<p><a href="xyldara://start">Back to Xyldara Start</a></p>
</div></body></html>
)HTML");
    QString out = html;
    out.replace(QStringLiteral("@@CSS@@"), css);
    return out.toUtf8();
}

} // namespace

#endif // XYLDARA_BROWSER_PAGES_H
