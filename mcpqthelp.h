// Copyright (C) 2025 Signal Slot Inc.
// SPDX-License-Identifier: BSD-3-Clause

#ifndef MCPQTHELP_H
#define MCPQTHELP_H

#include <QtCore/QDir>
#include <QtCore/QEventLoop>
#include <QtCore/QFileInfo>
#include <QtCore/QRegularExpression>
#include <QtCore/QStandardPaths>
#include <QtHelp/QHelpEngineCore>
#include <QtHelp/QHelpLink>
#include <QtHelp/QHelpSearchEngineCore>
#include <QtHelp/QHelpSearchResult>
#include <QtMcpServer/QMcpServer>

using namespace Qt::Literals::StringLiterals;

class McpQtHelp : public QMcpServer
{
    Q_OBJECT
public:
    explicit McpQtHelp(const QString &backend = u"stdio"_s, QObject *parent = nullptr)
        : QMcpServer(backend, parent)
    {
        const QString cacheDir = QStandardPaths::writableLocation(QStandardPaths::CacheLocation);
        QDir().mkpath(cacheDir);
        const QString collectionFile = cacheDir + u"/qthelp.qhc"_s;

        m_helpEngine = new QHelpEngineCore(collectionFile, this);
        m_helpEngine->setReadOnly(false);
        m_helpEngine->setupData();

        m_searchEngine = new QHelpSearchEngineCore(m_helpEngine, this);
        connect(m_searchEngine, &QHelpSearchEngineCore::indexingStarted,
                this, [this]() { m_indexing = true; });
        connect(m_searchEngine, &QHelpSearchEngineCore::indexingFinished,
                this, [this]() { m_indexing = false; });
    }

    QHash<QString, QString> toolDescriptions() const override {
        return {
            // Document management
            {u"addDocumentation"_s, u"Register a .qch file or directory of .qch files"_s},
            {u"addDocumentation/path"_s, u"Path to .qch file or directory containing .qch files"_s},
            {u"removeDocumentation"_s, u"Remove documentation by namespace"_s},
            {u"removeDocumentation/namespaceName"_s, u"Namespace to remove"_s},
            {u"listDocumentations"_s, u"List registered documentation namespaces"_s},
            {u"setVersion"_s, u"Switch to a specific Qt version's documentation"_s},
            {u"setVersion/version"_s, u"Qt version string (e.g. \"6.10.1\")"_s},
            // Search and read
            {u"lookup"_s, u"Look up documentation by class name, method name, or keyword"_s},
            {u"lookup/id"_s, u"Identifier to look up (e.g. \"QObject\", \"QString::append\")"_s},
            {u"read"_s, u"Read documentation content from a qthelp:// URL"_s},
            {u"read/url"_s, u"qthelp:// URL to read"_s},
            {u"search"_s, u"Full-text search across all registered documentation"_s},
            {u"search/query"_s, u"Search query string"_s},
            {u"search/limit"_s, u"Maximum number of results (default: 20)"_s},
        };
    }

    // --- Document management tools ---

    Q_INVOKABLE QString addDocumentation(const QString &path) {
        QFileInfo fi(path);
        if (!fi.exists())
            return u"Path not found: "_s + path;

        if (fi.isDir()) {
            QDir dir(path);
            const auto entries = dir.entryInfoList({u"*.qch"_s}, QDir::Files);
            int count = 0;
            QStringList errors;
            for (const auto &entry : entries) {
                if (m_helpEngine->registerDocumentation(entry.absoluteFilePath()))
                    ++count;
                else
                    errors << m_helpEngine->error();
            }
            if (count > 0)
                m_searchEngine->reindexDocumentation();
            QString result = u"Registered %1 of %2 documentation files."_s.arg(count).arg(entries.size());
            if (!errors.isEmpty())
                result += u"\nErrors:\n"_s + errors.join(u'\n');
            return result;
        }

        if (!m_helpEngine->registerDocumentation(path))
            return u"Failed to register: "_s + m_helpEngine->error();

        m_searchEngine->reindexDocumentation();
        return u"Registered: "_s + path;
    }

    Q_INVOKABLE QString removeDocumentation(const QString &namespaceName) {
        if (!m_helpEngine->unregisterDocumentation(namespaceName))
            return u"Failed to remove: "_s + m_helpEngine->error();
        m_searchEngine->reindexDocumentation();
        return u"Removed: "_s + namespaceName;
    }

    Q_INVOKABLE QStringList listDocumentations() const {
        return m_helpEngine->registeredDocumentations();
    }

    Q_INVOKABLE QString setVersion(const QString &version) {
        const auto namespaces = m_helpEngine->registeredDocumentations();
        for (const auto &ns : namespaces)
            m_helpEngine->unregisterDocumentation(ns);

        const QString docsPath = QDir::homePath() + u"/io/qt/release/Docs/Qt-"_s + version;
        QDir dir(docsPath);
        if (!dir.exists())
            return u"Version directory not found: "_s + docsPath;

        int count = 0;
        const auto entries = dir.entryInfoList({u"*.qch"_s}, QDir::Files);
        for (const auto &entry : entries) {
            if (m_helpEngine->registerDocumentation(entry.absoluteFilePath()))
                ++count;
        }

        m_searchEngine->reindexDocumentation();

        return u"Registered %1 documentation files from Qt %2. Reindexing..."_s.arg(count).arg(version);
    }

    // --- Search and read tools ---

    Q_INVOKABLE QString lookup(const QString &id) {
        auto results = m_helpEngine->documentsForIdentifier(id);
        if (results.isEmpty())
            results = m_helpEngine->documentsForKeyword(id);
        if (results.isEmpty())
            return u"No results found for: "_s + id;

        QString output;
        for (const auto &link : results)
            output += link.title + u" - " + link.url.toString() + u'\n';
        return output.trimmed();
    }

    Q_INVOKABLE QString read(const QString &url) {
        QUrl qurl(url);
        const QString fragment = qurl.fragment();
        qurl.setFragment(QString());

        const QByteArray data = m_helpEngine->fileData(qurl);
        if (data.isEmpty())
            return u"No content found for: "_s + url;

        QString html = QString::fromUtf8(data);

        if (!fragment.isEmpty()) {
            const QString section = extractSection(html, fragment);
            if (!section.isEmpty())
                html = section;
        }

        return htmlToPlainText(html);
    }

    Q_INVOKABLE QString search(const QString &query, int limit = 20) {
        if (m_indexing)
            return u"Indexing in progress, please try again later."_s;

        QEventLoop loop;
        connect(m_searchEngine, &QHelpSearchEngineCore::searchingFinished,
                &loop, &QEventLoop::quit,
                Qt::ConnectionType(Qt::DirectConnection | Qt::SingleShotConnection));
        m_searchEngine->search(query);
        loop.exec();

        const int count = qMin(limit, m_searchEngine->searchResultCount());
        const auto searchResults = m_searchEngine->searchResults(0, count);
        QString output;
        for (const auto &sr : searchResults) {
            QUrl url = sr.url();
            const QString fragment = findFragment(url, query);
            if (!fragment.isEmpty())
                url.setFragment(fragment);
            output += sr.title() + u'\n' + url.toString();
            if (!sr.snippet().isEmpty())
                output += u'\n' + sr.snippet();
            output += u"\n\n"_s;
        }
        if (output.isEmpty())
            return u"No search results found."_s;
        return output.trimmed();
    }

private:
    QString findFragment(const QUrl &url, const QString &query) const {
        const QByteArray data = m_helpEngine->fileData(url);
        if (data.isEmpty())
            return {};

        const QString html = QString::fromUtf8(data);

        // Find query text position in HTML (case-insensitive)
        int pos = html.indexOf(query, 0, Qt::CaseInsensitive);
        if (pos < 0) {
            // Try individual words, longest first
            auto words = query.split(u' ', Qt::SkipEmptyParts);
            std::sort(words.begin(), words.end(), [](const auto &a, const auto &b) {
                return a.size() > b.size();
            });
            for (const auto &word : words) {
                if (word.size() < 3)
                    continue;
                pos = html.indexOf(word, 0, Qt::CaseInsensitive);
                if (pos >= 0)
                    break;
            }
        }
        if (pos < 0)
            return {};

        // Find the <!-- $$$ marker before this position
        const int sectionStart = html.lastIndexOf(u"<!-- $$$"_s, pos);
        if (sectionStart < 0)
            return {};

        // Find the closest id="..." before the match position, within the section
        static const QRegularExpression idRe(u"id=\"([^\"]+)\""_s);
        auto it = idRe.globalMatch(html, sectionStart);
        QString bestId;
        while (it.hasNext()) {
            auto match = it.next();
            if (match.capturedStart() > pos)
                break;
            bestId = match.captured(1);
        }
        if (!bestId.isEmpty())
            return bestId;

        return {};
    }

    static QString extractSection(const QString &html, const QString &fragment) {
        // Find element with id="fragment"
        const QString idAttr = u"id=\""_s + fragment + u"\""_s;
        const int idPos = html.indexOf(idAttr);
        if (idPos < 0)
            return {};

        // Search backward for nearest <!-- $$$ marker
        const int startMarker = html.lastIndexOf(u"<!-- $$$"_s, idPos);
        if (startMarker < 0)
            return {};

        // Search forward for nearest <!-- @@@ marker
        const int endMarkerStart = html.indexOf(u"<!-- @@@"_s, idPos);
        if (endMarkerStart < 0)
            return html.mid(startMarker);

        const int endMarkerEnd = html.indexOf(u"-->"_s, endMarkerStart);
        if (endMarkerEnd < 0)
            return html.mid(startMarker);

        return html.mid(startMarker, endMarkerEnd + 3 - startMarker);
    }

    static QString htmlToPlainText(const QString &html) {
        QString result = html;

        // Remove script and style blocks
        static const QRegularExpression scriptRe(u"<script[^>]*>.*?</script>"_s,
            QRegularExpression::DotMatchesEverythingOption | QRegularExpression::CaseInsensitiveOption);
        static const QRegularExpression styleRe(u"<style[^>]*>.*?</style>"_s,
            QRegularExpression::DotMatchesEverythingOption | QRegularExpression::CaseInsensitiveOption);
        result.replace(scriptRe, QString());
        result.replace(styleRe, QString());

        // Convert block element closing tags to newlines
        static const QRegularExpression blockCloseRe(u"</(?:p|div|h[1-6]|li|tr|dt|dd)>"_s,
            QRegularExpression::CaseInsensitiveOption);
        result.replace(blockCloseRe, u"\n"_s);

        // Handle <br> tags
        static const QRegularExpression brRe(u"<br[^>]*/?>|<br>"_s,
            QRegularExpression::CaseInsensitiveOption);
        result.replace(brRe, u"\n"_s);

        // Remove remaining tags
        static const QRegularExpression tagRe(u"<[^>]+>"_s);
        result.replace(tagRe, QString());

        // Decode HTML entities
        result.replace(u"&nbsp;"_s, u" "_s);
        result.replace(u"&amp;"_s, u"&"_s);
        result.replace(u"&lt;"_s, u"<"_s);
        result.replace(u"&gt;"_s, u">"_s);
        result.replace(u"&quot;"_s, u"\""_s);
        result.replace(u"&#39;"_s, u"'"_s);
        result.replace(u"&apos;"_s, u"'"_s);

        // Normalize whitespace
        static const QRegularExpression spaceRe(u"[ \\t]+"_s);
        result.replace(spaceRe, u" "_s);
        static const QRegularExpression nlRe(u"\n{3,}"_s);
        result.replace(nlRe, u"\n\n"_s);
        static const QRegularExpression lineSpaceRe(u" *\n *"_s);
        result.replace(lineSpaceRe, u"\n"_s);

        return result.trimmed();
    }

    QHelpEngineCore *m_helpEngine = nullptr;
    QHelpSearchEngineCore *m_searchEngine = nullptr;
    bool m_indexing = false;
};

#endif // MCPQTHELP_H
