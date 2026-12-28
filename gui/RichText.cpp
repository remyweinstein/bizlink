// The formatting of an invitation being written. GPLv2+
#include "RichText.h"
#include <QClipboard>
#include <QGuiApplication>
#include <QMimeData>
#include <QTextBlock>
#include <QTextDocument>
#include <QUrl>
#include <algorithm>

static bool isNumbers(const QTextList *list) { return list->format().style()<=QTextListFormat::ListDecimal; }

RichText::RichText(QObject *parent) : QObject(parent)
{
    connect(this,&RichText::moved,this,[this] {
        // Typing moves the cursor too, before the document tells that it has changed.
        if (pendingAt>=0 && typed<=0 && (at!=pendingAt || from!=to)) pendingAt=-1;
        Q_EMIT stateChanged();
    });
}

void RichText::setDocument(QQuickTextDocument *next)
{
    if (source==next) return;
    if (text()) text()->disconnect(this);
    source=next;
    pendingAt=-1;
    if (auto doc=text()) {
        doc->setIndentWidth(26);
        connect(doc,&QTextDocument::contentsChange,this,[this](int position,int removed,int added) {
            if (pendingAt<0) return;
            typed=position<=pendingAt?added-removed:0;
            if (typed<=0) pendingAt=-1;
        });
        // The document may not be changed before it has told about the first change.
        connect(doc,&QTextDocument::contentsChanged,this,[this] {
            if (pendingAt>=0 && typed>0) {
                QTextCursor cursor(text());
                const int last=text()->characterCount()-1;
                cursor.setPosition(qMin(pendingAt,last));
                cursor.setPosition(qMin(pendingAt+typed,last),QTextCursor::KeepAnchor);
                pendingAt=-1; typed=0;
                cursor.joinPreviousEditBlock();
                cursor.setCharFormat(pending);
                cursor.endEditBlock();
            }
            Q_EMIT stateChanged();
        });
    }
    Q_EMIT documentChanged();
    Q_EMIT stateChanged();
}

QTextCursor RichText::selection() const
{
    QTextCursor cursor(text());
    const int last=text()->characterCount()-1;
    cursor.setPosition(qBound(0,from==to?at:from,last));
    if (from!=to) cursor.setPosition(qBound(0,to,last),QTextCursor::KeepAnchor);
    return cursor;
}

QTextCharFormat RichText::here() const
{
    return pendingAt>=0?pending:selection().charFormat();
}

QVariantMap RichText::state() const
{
    if (!text()) return {};
    const auto format=here();
    const auto list=selection().currentList();
    const int size=format.intProperty(QTextFormat::FontPixelSize);
    return {{"bold",format.fontWeight()>=QFont::DemiBold},{"italic",format.fontItalic()},{"underline",format.fontUnderline()},
            {"bullets",list && !isNumbers(list)},{"numbers",list && isNumbers(list)},{"size",size>0?size:usualSize},
            {"color",format.hasProperty(QTextFormat::ForegroundBrush)?format.foreground().color().name():QString()},
            {"mark",format.hasProperty(QTextFormat::BackgroundBrush)?format.background().color().name():QString()}};
}

void RichText::change(const std::function<void(QTextCharFormat &)> &edit)
{
    if (!text()) return;
    auto cursor=selection();
    if (!cursor.hasSelection()) {
        pending=here();
        edit(pending);
        pendingAt=cursor.position();
        Q_EMIT stateChanged();
        return;
    }
    struct Run { int from, to; QTextCharFormat format; };
    QList<Run> runs;
    const int first=cursor.selectionStart(),last=cursor.selectionEnd();
    for (auto block=text()->findBlock(first);block.isValid() && block.position()<last;block=block.next())
        for (auto it=block.begin();!it.atEnd();++it) {
            const auto part=it.fragment();
            const int a=qMax(first,part.position()),b=qMin(last,part.position()+part.length());
            if (a<b) runs.append({a,b,part.charFormat()});
        }
    cursor.beginEditBlock();
    for (auto &run:runs) {
        edit(run.format);
        cursor.setPosition(run.from);
        cursor.setPosition(run.to,QTextCursor::KeepAnchor);
        cursor.setCharFormat(run.format);
    }
    cursor.endEditBlock();
    Q_EMIT stateChanged();
}

QList<QTextBlock> RichText::blocks() const
{
    const auto cursor=selection();
    QList<QTextBlock> found;
    for (auto block=text()->findBlock(cursor.selectionStart());block.isValid();block=block.next()) {
        if (!found.isEmpty() && block.position()>=cursor.selectionEnd()) break;
        found.append(block);
    }
    return found;
}

// Into the list above it of the same kind and level, or into a new one.
void RichText::enlist(QTextBlock block,bool numbers,int level)
{
    QTextCursor cursor(block);
    auto format=block.blockFormat();
    format.setIndent(0);
    cursor.setBlockFormat(format);
    for (auto above=block.previous();above.isValid() && above.textList();above=above.previous()) {
        const auto list=above.textList();
        if (list->format().indent()>level) continue;
        if (list->format().indent()<level || isNumbers(list)!=numbers) break;
        list->add(block);
        return;
    }
    QTextListFormat kind;
    kind.setStyle(numbers?QTextListFormat::ListDecimal:QTextListFormat::ListDisc);
    kind.setIndent(level);
    cursor.createList(kind);
}

void RichText::unlist(QTextBlock block,int level)
{
    if (auto list=block.textList()) list->remove(block);
    auto format=block.blockFormat();
    format.setIndent(qBound(0,level,8));
    QTextCursor(block).setBlockFormat(format);
}

void RichText::toggle(const QString &what)
{
    if (!text()) return;
    const bool on=!state().value(what).toBool();
    if (what=="bold") change([on](QTextCharFormat &f) { f.setFontWeight(on?QFont::Bold:QFont::Normal); });
    else if (what=="italic") change([on](QTextCharFormat &f) { f.setFontItalic(on); });
    else if (what=="underline") change([on](QTextCharFormat &f) { f.setFontUnderline(on); });
    else if (what=="bullets" || what=="numbers") {
        const bool numbers=what=="numbers";
        const auto chosen=blocks();
        const bool all=std::all_of(chosen.cbegin(),chosen.cend(),[&](const QTextBlock &block) {
            return block.textList() && isNumbers(block.textList())==numbers;
        });
        auto cursor=selection();
        cursor.beginEditBlock();
        for (const auto &block:chosen) {
            const auto list=block.textList();
            const int level=list?list->format().indent():block.blockFormat().indent()+1;
            if (all) unlist(block,level-1);
            else if (!list || isNumbers(list)!=numbers) enlist(block,numbers,level);
        }
        cursor.endEditBlock();
        Q_EMIT stateChanged();
    }
}

void RichText::put(const QString &what,const QVariant &value)
{
    if (what=="size") {
        const int size=value.toInt();
        change([size](QTextCharFormat &f) {
            f.clearProperty(QTextFormat::FontPointSize);
            f.clearProperty(QTextFormat::FontSizeAdjustment);
            if (size>0 && size!=usualSize) f.setProperty(QTextFormat::FontPixelSize,size);
            else f.clearProperty(QTextFormat::FontPixelSize);
        });
    } else if (what=="color" || what=="mark") {
        const auto property=what=="color"?QTextFormat::ForegroundBrush:QTextFormat::BackgroundBrush;
        const QColor color(value.toString());
        change([property,color](QTextCharFormat &f) {
            if (color.isValid()) f.setProperty(property,QBrush(color)); else f.clearProperty(property);
        });
    }
}

void RichText::indent(int step)
{
    if (!text()) return;
    auto cursor=selection();
    cursor.beginEditBlock();
    for (const auto &block:blocks()) {
        const auto list=block.textList();
        if (!list) { unlist(block,block.blockFormat().indent()+step); continue; }
        const int level=list->format().indent()+step;
        if (level<1) unlist(block,0);
        else if (level<=8) enlist(block,isNumbers(list),level);
    }
    cursor.endEditBlock();
    Q_EMIT stateChanged();
}

bool RichText::leaveList()
{
    if (!text() || from!=to) return false;
    const auto block=selection().block();
    if (!block.textList() || block.length()>1) return false;
    indent(-1);
    return true;
}

void RichText::insert(const QString &words)
{
    if (text()) selection().insertText(words);
}

void RichText::paste()
{
    const auto data=QGuiApplication::clipboard()->mimeData();
    if (!text() || !data) return;
    if (data->hasHtml()) {
        QTextDocument page;
        page.setHtml(data->html());
        if (const auto html=clean(page,false); !html.isEmpty()) {
            selection().insertHtml(html);
            return;
        }
    }
    if (data->hasText()) insert(data->text());
}

QString RichText::html() const
{
    return text()?clean(*text(),true):QString();
}

QString RichText::clean(const QTextDocument &text,bool sizes)
{
    struct Open { QTextList *list; QString tag; };
    QList<Open> open;   // the lists around, each with an item not ended yet
    QString html;
    int kept=0;         // up to the last line with text: empty ones at the end are of no use
    const auto close=[&] {
        const auto last=open.takeLast();
        html+="</li></"+last.tag+">";
    };
    for (auto block=text.begin();block.isValid();block=block.next()) {
        QString line;
        for (auto it=block.begin();!it.atEnd();++it) {
            const auto part=it.fragment();
            QString words;
            for (const QChar c:part.text()) {
                if (c==QChar::ObjectReplacementCharacter) continue;   // a picture
                if (c==QChar::LineSeparator) words+='\n';
                else if (c=='\t') words+=QString(4,QChar::Nbsp);
                else if (c.unicode()>=0x20 && c.unicode()<0xfffe) words+=c;
            }
            if (words.isEmpty()) continue;
            words=words.toHtmlEscaped();
            if (line.isEmpty() && words.startsWith(' ')) words[0]=QChar::Nbsp;
            words.replace("  ",QString(QChar::Nbsp)+' ').replace('\n',"<br>");
            const auto format=part.charFormat();
            const QUrl link(format.anchorHref());
            const bool isLink=QStringList{"http","https","mailto"}.contains(link.scheme().toLower());
            QString style;
            if (!isLink && format.hasProperty(QTextFormat::ForegroundBrush)) style+="color:"+format.foreground().color().name()+";";
            if (format.hasProperty(QTextFormat::BackgroundBrush) && format.background().color().alpha()>0)
                style+="background-color:"+format.background().color().name()+";";
            // The usual text of the editor becomes the usual 11 points of a mail.
            if (const int size=format.intProperty(QTextFormat::FontPixelSize); sizes && size>0 && size!=usualSize)
                style+=QStringLiteral("font-size:%1pt;").arg(qRound(size*11.0/usualSize));
            if (format.fontUnderline() && !isLink) words="<u>"+words+"</u>";
            if (format.fontItalic()) words="<i>"+words+"</i>";
            if (format.fontWeight()>=QFont::DemiBold) words="<b>"+words+"</b>";
            if (!style.isEmpty()) words="<span style=\""+style+"\">"+words+"</span>";
            if (isLink) words="<a href=\""+link.toString(QUrl::FullyEncoded).toHtmlEscaped()+"\">"+words+"</a>";
            line+=words;
        }
        const bool empty=line.isEmpty();
        if (empty && html.isEmpty()) continue;
        if (const auto list=block.textList()) {
            const bool known=std::any_of(open.cbegin(),open.cend(),[&](const Open &o) { return o.list==list; });
            while (!open.isEmpty() && open.last().list!=list && (known || open.last().list->format().indent()>=list->format().indent())) close();
            if (known) html+="</li><li>";
            else {
                open.append({list,isNumbers(list)?QStringLiteral("ol"):QStringLiteral("ul")});
                html+="<"+open.last().tag+"><li>";
            }
            html+=line;
            // An item stays open for the lists inside it, so nothing after it can be cut off here.
            kept=-1;
        } else {
            while (!open.isEmpty()) { close(); kept=int(html.size()); }
            const int level=block.blockFormat().indent();
            html+=level>0?QStringLiteral("<div style=\"margin-left:%1px\">").arg(level*40):QStringLiteral("<div>");
            html+=(empty?QStringLiteral("<br>"):line)+"</div>";
            if (!empty) kept=int(html.size());
        }
    }
    if (!open.isEmpty()) {
        while (!open.isEmpty()) close();
        kept=int(html.size());
    }
    return html.left(qMax(kept,0));
}
