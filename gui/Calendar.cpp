// Exchange calendar for the portable Qt backends. GPLv2+
#include "Calendar.h"
#include <QCoreApplication>
#include <QXmlStreamReader>
#include <QRegularExpression>
#include <QTimeZone>
#include <QUrl>
#include <algorithm>

QString Calendar::conferenceKey(QString link)
{
    link=link.trimmed();
    static const QRegularExpression sip(
        R"(^(?:(?:conf|meet):)?(?:sip:)?([^@/;?\s]+@[^/;?\s]+)(?:;gruu)?;opaque=app:conf:(?:focus|audio-video):id:([^:/;?\s]+)(?:[;?].*)?$)",
        QRegularExpression::CaseInsensitiveOption);
    auto endpoint=sip.match(QUrl::fromPercentEncoding(link.toUtf8()));
    if (endpoint.hasMatch()) return (endpoint.captured(1)+"/"+endpoint.captured(2)).toLower();

    const QUrl url(link);
    if (!url.isValid() || url.scheme()!="https" || url.host().isEmpty() || !url.userInfo().isEmpty())
        return {};
    const auto parts=url.path().split('/',Qt::SkipEmptyParts);
    if (parts.size()<2 || (!url.host().startsWith("meet.",Qt::CaseInsensitive)
        && (parts.size()<3 || parts.at(parts.size()-3).compare("meet",Qt::CaseInsensitive)!=0)))
        return {};
    return (parts.at(parts.size()-2)+"/"+parts.last()).toLower();
}

QString Calendar::conferenceTitle(QString title)
{
    title=title.trimmed();
    // Exchange in Russian names a meeting without a subject so (data, not text).
    if (title.compare(QStringLiteral("\u0411\u0435\u0437 \u0442\u0435\u043c\u044b"),Qt::CaseInsensitive)==0 ||
        title.compare(QStringLiteral("(\u0431\u0435\u0437 \u0442\u0435\u043c\u044b)"),Qt::CaseInsensitive)==0 ||
        title.compare("(no subject)",Qt::CaseInsensitive)==0)
        return {};
    return title;
}

QByteArray Calendar::request(QDate from)
{
    return QStringLiteral(R"xml(<?xml version="1.0" encoding="utf-8"?>
        <soap:Envelope xmlns:soap="http://schemas.xmlsoap.org/soap/envelope/"
                       xmlns:t="http://schemas.microsoft.com/exchange/services/2006/types"
                       xmlns:m="http://schemas.microsoft.com/exchange/services/2006/messages">
          <soap:Header><t:RequestServerVersion Version="Exchange2010_SP2"/></soap:Header>
          <soap:Body>
            <m:FindItem Traversal="Shallow">
              <m:ItemShape>
                <t:BaseShape>IdOnly</t:BaseShape>
                <t:AdditionalProperties>
                  <t:FieldURI FieldURI="item:Subject"/>
                  <t:FieldURI FieldURI="calendar:Start"/>
                  <t:FieldURI FieldURI="calendar:End"/>
                  <t:FieldURI FieldURI="calendar:Location"/>
                  <t:FieldURI FieldURI="calendar:Organizer"/>
                  <t:FieldURI FieldURI="calendar:IsAllDayEvent"/>
                  <t:FieldURI FieldURI="calendar:IsCancelled"/>
                  <t:FieldURI FieldURI="calendar:IsMeeting"/>
                  <t:FieldURI FieldURI="calendar:MyResponseType"/>
                  <t:FieldURI FieldURI="calendar:CalendarItemType"/>
                  <t:FieldURI FieldURI="calendar:IsResponseRequested"/>
                  <t:FieldURI FieldURI="item:ReminderIsSet"/>
                  <t:FieldURI FieldURI="item:ReminderMinutesBeforeStart"/>
                  <t:ExtendedFieldURI DistinguishedPropertySetId="PublicStrings" PropertyName="OnlineMeetingExternalLink" PropertyType="String"/>
                  <t:ExtendedFieldURI DistinguishedPropertySetId="PublicStrings" PropertyName="OnlineMeetingConfLink" PropertyType="String"/>
                </t:AdditionalProperties>
              </m:ItemShape>
              <m:CalendarView MaxEntriesReturned="400" StartDate="%1" EndDate="%2"/>
              <m:ParentFolderIds><t:DistinguishedFolderId Id="calendar"/></m:ParentFolderIds>
            </m:FindItem>
          </soap:Body>
        </soap:Envelope>)xml").arg(from.addDays(-7).startOfDay().toUTC().toString(Qt::ISODate),
            from.addDays(30).startOfDay().toUTC().toString(Qt::ISODate)).toUtf8();
}

QVariantList Calendar::parse(const QByteArray &body,QString &error)
{
    error.clear();
    QXmlStreamReader xml(body);
    QVariantList list;
    QVariantMap item;
    bool inside=false,ok=false;
    while (!xml.atEnd()) {
        xml.readNext();
        auto tag=xml.name().toString();
        if (xml.isEndElement() && tag=="CalendarItem") {
            if (!item.take("reminds").toBool()) item.remove("reminder");
            if (item.contains("id") && item.contains("start") && item.contains("end")) list.append(item);
            inside=false;
        }
        if (!xml.isStartElement()) continue;
        if (tag=="ResponseCode") {
            auto code=xml.readElementText();
            if (code!="NoError") { error="Exchange · "+code; return {}; }
            ok=true;
        } else if (tag=="CalendarItem") {
            inside=true;
            item={{"title",QCoreApplication::translate("Calendar","No subject")},{"link",""}};
        } else if (inside) {
            if (tag=="ItemId") item["id"]=xml.attributes().value("Id").toString();
            if (tag=="Subject") item["title"]=xml.readElementText();
            if (tag=="Location") item["location"]=xml.readElementText();
            if (tag=="Name") item["organizer"]=xml.readElementText();
            if (tag=="IsCancelled") item["cancelled"]=xml.readElementText()=="true";
            if (tag=="IsMeeting") item["isMeeting"]=xml.readElementText()=="true";
            if (tag=="MyResponseType") {
                auto answer=xml.readElementText();
                item["response"]=answer.left(1).toLower()+answer.mid(1);   // as the Swift module names them
            }
            if (tag=="IsResponseRequested") item["wanted"]=xml.readElementText()!="false";
            if (tag=="ReminderIsSet") item["reminds"]=xml.readElementText()=="true";
            if (tag=="ReminderMinutesBeforeStart") item["reminder"]=xml.readElementText().toInt();
            if (tag=="CalendarItemType") item["recurring"]=xml.readElementText()!="Single";
            if (tag=="IsAllDayEvent") item["allDay"]=xml.readElementText()=="true";
            if (tag=="Start" || tag=="End") {
                auto t=QDateTime::fromString(xml.readElementText(),Qt::ISODate);
                if (t.isValid()) item[tag.toLower()]=t.toSecsSinceEpoch();
            }
            if (tag=="Value") {
                auto link=xml.readElementText();
                if (link.startsWith("conf:sip:",Qt::CaseInsensitive) || link.startsWith("sip:",Qt::CaseInsensitive))
                    item["conferenceLink"]=link;
                if (link.startsWith("https://") || link.startsWith("conf:sip:")) item["link"]=link;
            }
        }
    }
    if (xml.hasError() || !ok) { error=QCoreApplication::translate("Calendar","Could not read the Exchange calendar."); return {}; }
    std::sort(list.begin(),list.end(),[](const QVariant &a,const QVariant &b){
        return a.toMap()["start"].toLongLong()<b.toMap()["start"].toLongLong();
    });
    return list;
}

QByteArray Calendar::detailsRequest(const QString &id)
{
    return QStringLiteral(R"xml(<?xml version="1.0" encoding="utf-8"?>
      <s:Envelope xmlns:s="http://schemas.xmlsoap.org/soap/envelope/"
          xmlns:t="http://schemas.microsoft.com/exchange/services/2006/types"
          xmlns:m="http://schemas.microsoft.com/exchange/services/2006/messages">
        <s:Header><t:RequestServerVersion Version="Exchange2010_SP2"/></s:Header>
        <s:Body><m:GetItem>
          <m:ItemShape><t:BaseShape>IdOnly</t:BaseShape><t:BodyType>Text</t:BodyType>
            <t:AdditionalProperties>
              <t:FieldURI FieldURI="item:Body"/>
              <t:FieldURI FieldURI="calendar:RequiredAttendees"/>
              <t:FieldURI FieldURI="calendar:OptionalAttendees"/>
            </t:AdditionalProperties>
          </m:ItemShape>
          <m:ItemIds><t:ItemId Id="%1"/></m:ItemIds>
        </m:GetItem></s:Body>
      </s:Envelope>)xml").arg(id.toHtmlEscaped()).toUtf8();
}

QVariantMap Calendar::parseDetails(const QByteArray &body)
{
    QXmlStreamReader xml(body);
    QStringList required,optional;
    QStringList *group=nullptr;
    QString text,name,email;
    bool ok=false,inside=false,found=false;
    while (!xml.atEnd()) {
        xml.readNext();
        const auto tag=xml.name().toString();
        if (xml.isEndElement()) {
            if (tag=="CalendarItem") inside=false;
            if (tag=="Attendee" && group && !(name.isEmpty() && email.isEmpty()))
                group->append(name.isEmpty()?email:name);
            if (tag=="RequiredAttendees" || tag=="OptionalAttendees") group=nullptr;
        }
        if (!xml.isStartElement()) continue;
        if (tag=="ResponseCode") {
            auto code=xml.readElementText();
            if (code!="NoError") return {{"error","Exchange · "+code}};
            ok=true;
        }
        if (tag=="CalendarItem") inside=found=true;
        if (!inside) continue;
        if (tag=="Body") text=xml.readElementText().trimmed();
        if (tag=="RequiredAttendees") group=&required;
        if (tag=="OptionalAttendees") group=&optional;
        if (tag=="Attendee") { name.clear(); email.clear(); }
        if (group && tag=="Name") name=xml.readElementText();
        if (group && tag=="EmailAddress") email=xml.readElementText();
    }
    if (!ok || !found || xml.hasError()) return {{"error",QCoreApplication::translate("Calendar","Could not read the Exchange invitation.")}};
    return {{"description",text},{"required",required},{"optional",optional}};
}

static QByteArray envelope(const QString &body)
{
    return QStringLiteral(R"xml(<?xml version="1.0" encoding="utf-8"?>
      <s:Envelope xmlns:s="http://schemas.xmlsoap.org/soap/envelope/"
          xmlns:t="http://schemas.microsoft.com/exchange/services/2006/types"
          xmlns:m="http://schemas.microsoft.com/exchange/services/2006/messages">
        <s:Header><t:RequestServerVersion Version="Exchange2010_SP2"/></s:Header>
        <s:Body>%1</s:Body>
      </s:Envelope>)xml").arg(body).toUtf8();
}

QByteArray Calendar::picturesRequest(const QString &id)
{
    // HasAttachments is of no help: Exchange does not count the pictures of the text there.
    return envelope(QStringLiteral(R"xml(<m:GetItem>
          <m:ItemShape><t:BaseShape>IdOnly</t:BaseShape><t:BodyType>HTML</t:BodyType>
            <t:AdditionalProperties>
              <t:FieldURI FieldURI="item:Body"/>
              <t:FieldURI FieldURI="item:Attachments"/>
            </t:AdditionalProperties>
          </m:ItemShape>
          <m:ItemIds><t:ItemId Id="%1"/></m:ItemIds>
        </m:GetItem>)xml").arg(id.toHtmlEscaped()));
}

QStringList Calendar::parsePictures(const QByteArray &body)
{
    struct File { QString id, contentId, type; qint64 size=0; bool isInline=false; };
    QXmlStreamReader xml(body);
    QList<File> files;
    QString html;
    bool inside=false;
    while (!xml.atEnd()) {
        xml.readNext();
        const auto tag=xml.name();
        if (xml.isEndElement() && tag==QLatin1String("FileAttachment")) inside=false;
        if (!xml.isStartElement()) continue;
        if (tag==QLatin1String("Body") && xml.namespaceUri()!=QLatin1String("http://schemas.xmlsoap.org/soap/envelope/"))
            html=xml.readElementText();
        else if (tag==QLatin1String("FileAttachment")) { files.append(File()); inside=true; }
        else if (!inside) continue;
        else if (tag==QLatin1String("AttachmentId")) files.last().id=xml.attributes().value("Id").toString();
        else if (tag==QLatin1String("ContentId")) files.last().contentId=xml.readElementText().trimmed();
        else if (tag==QLatin1String("ContentType")) files.last().type=xml.readElementText().trimmed().toLower();
        else if (tag==QLatin1String("Size")) files.last().size=xml.readElementText().toLongLong();
        else if (tag==QLatin1String("IsInline")) files.last().isInline=xml.readElementText()=="true";
    }
    if (xml.hasError()) return {};
    // An answer over 8 MiB is refused, and base64 makes a third more of the files.
    qint64 room=5*1024*1024;
    QStringList ids;
    const auto add=[&](const File &file) {
        if (file.id.isEmpty() || ids.contains(file.id) || file.size>room) return;
        room-=file.size;
        ids.append(file.id);
    };
    static const QRegularExpression image(R"re(<img\b[^>]*?\bsrc\s*=\s*["']?cid:([^"'\s>]+))re",QRegularExpression::CaseInsensitiveOption);
    for (auto it=image.globalMatch(html);it.hasNext();) {
        const auto name=it.next().captured(1);
        for (const auto &file:files)
            if (!file.contentId.isEmpty() && (file.contentId==name || file.contentId==QUrl::fromPercentEncoding(name.toUtf8()))) {
                add(file);
                break;
            }
    }
    for (const auto &file:files)
        if (!file.isInline && file.type.startsWith("image/")) add(file);
    return ids;
}

QByteArray Calendar::attachmentsRequest(const QStringList &ids)
{
    QString list;
    for (const auto &id:ids) list+="<t:AttachmentId Id=\""+id.toHtmlEscaped()+"\"/>";
    return envelope("<m:GetAttachment><m:AttachmentIds>"+list+"</m:AttachmentIds></m:GetAttachment>");
}

QList<QByteArray> Calendar::parseAttachments(const QByteArray &body)
{
    QXmlStreamReader xml(body);
    QList<QByteArray> files;
    while (!xml.atEnd())
        if (xml.readNext()==QXmlStreamReader::StartElement && xml.name()==QLatin1String("Content"))
            files.append(QByteArray::fromBase64(xml.readElementText().toLatin1()));
    return files;
}

QByteArray Calendar::createRequest(const QVariantMap &meeting)
{
    const auto text=[&](const char *key) { return meeting.value(key).toString().trimmed(); };
    const auto time=[&](const char *key) {
        return QDateTime::fromSecsSinceEpoch(meeting.value(key).toLongLong()).toUTC().toString(Qt::ISODate);
    };
    const auto property=[](const char *name,const QString &value) {
        return QStringLiteral("<t:ExtendedProperty><t:ExtendedFieldURI DistinguishedPropertySetId=\"PublicStrings\" "
            "PropertyName=\"%1\" PropertyType=\"String\"/><t:Value>%2</t:Value></t:ExtendedProperty>")
            .arg(QLatin1String(name),value.toHtmlEscaped());
    };
    const auto link=text("link");
    const auto title=QCoreApplication::translate("Calendar","Skype meeting");
    // The properties are for the calendar, but not every program shows them: the link is in the text too.
    QString html;
    if (const auto words=text("text"); !words.isEmpty())
        html="<p>"+words.toHtmlEscaped().replace('\n',"<br>")+"</p>";
    if (!link.isEmpty()) html+=(html.isEmpty()?QString():QStringLiteral("<hr>"))+QStringLiteral("<p><b>%1</b><br><a href=\"%2\">%2</a></p>")
        .arg(QCoreApplication::translate("Calendar","Join the Skype meeting").toHtmlEscaped(),link.toHtmlEscaped());

    QString people;
    for (const auto &address:meeting.value("people").toStringList())
        people+="<t:Attendee><t:Mailbox><t:EmailAddress>"+address.toHtmlEscaped()+"</t:EmailAddress></t:Mailbox></t:Attendee>";
    const bool invite=!people.isEmpty();
    if (invite) people="<t:RequiredAttendees>"+people+"</t:RequiredAttendees>";
    const auto place=text("location");
    // Without it the invitation tells the time in UTC.
    const auto zone=QString::fromUtf8(QTimeZone::ianaIdToWindowsId(QTimeZone::systemTimeZoneId()));
    const auto context=zone.isEmpty() ? QString()
        : "<t:TimeZoneContext><t:TimeZoneDefinition Id=\""+zone.toHtmlEscaped()+"\"/></t:TimeZoneContext>";

    // One arg() for all: the words of the user may have a "%1" of their own. The order is that of the schema.
    const auto item=QStringLiteral("<t:CalendarItem><t:Subject>%1</t:Subject><t:Body BodyType=\"HTML\">%2</t:Body>"
        "<t:ReminderIsSet>true</t:ReminderIsSet><t:ReminderMinutesBeforeStart>15</t:ReminderMinutesBeforeStart>%3"
        "<t:Start>%4</t:Start><t:End>%5</t:End><t:LegacyFreeBusyStatus>Busy</t:LegacyFreeBusyStatus>"
        "<t:Location>%6</t:Location>%7%8</t:CalendarItem>")
        .arg(text("title").toHtmlEscaped(),html.toHtmlEscaped(),
             link.isEmpty()?QString():property("OnlineMeetingExternalLink",link)+property("OnlineMeetingConfLink","conf:"+text("conference")),
             time("start"),time("end"),(place.isEmpty() && !link.isEmpty()?title:place).toHtmlEscaped(),
             !invite?QString():QStringLiteral("<t:IsResponseRequested>%1</t:IsResponseRequested>").arg(meeting.value("wanted",true).toBool()?"true":"false"),people);
    return QStringLiteral(R"xml(<?xml version="1.0" encoding="utf-8"?>
      <s:Envelope xmlns:s="http://schemas.xmlsoap.org/soap/envelope/"
          xmlns:t="http://schemas.microsoft.com/exchange/services/2006/types"
          xmlns:m="http://schemas.microsoft.com/exchange/services/2006/messages">
        <s:Header><t:RequestServerVersion Version="Exchange2010_SP2"/>%1</s:Header>
        <s:Body><m:CreateItem SendMeetingInvitations="%2">
          <m:SavedItemFolderId><t:DistinguishedFolderId Id="calendar"/></m:SavedItemFolderId>
          <m:Items>%3</m:Items>
        </m:CreateItem></s:Body>
      </s:Envelope>)xml").arg(context,invite?QStringLiteral("SendToAllAndSaveCopy"):QStringLiteral("SendToNone"),item).toUtf8();
}

QByteArray Calendar::changeKeyRequest(const QString &id)
{
    return QStringLiteral(R"xml(<?xml version="1.0" encoding="utf-8"?>
      <s:Envelope xmlns:s="http://schemas.xmlsoap.org/soap/envelope/"
          xmlns:t="http://schemas.microsoft.com/exchange/services/2006/types"
          xmlns:m="http://schemas.microsoft.com/exchange/services/2006/messages">
        <s:Header><t:RequestServerVersion Version="Exchange2010_SP2"/></s:Header>
        <s:Body><m:GetItem>
          <m:ItemShape><t:BaseShape>IdOnly</t:BaseShape></m:ItemShape>
          <m:ItemIds><t:ItemId Id="%1"/></m:ItemIds>
        </m:GetItem></s:Body>
      </s:Envelope>)xml").arg(id.toHtmlEscaped()).toUtf8();
}

QString Calendar::changeKey(const QByteArray &body)
{
    QXmlStreamReader xml(body);
    while (!xml.atEnd())
        if (xml.readNext()==QXmlStreamReader::StartElement && xml.name()==QLatin1String("ItemId"))
            return xml.attributes().value("ChangeKey").toString();
    return {};
}

QByteArray Calendar::answerRequest(const QString &id,const QString &key,const QString &answer,const QString &text)
{
    const auto element=answer=="accept"?QStringLiteral("AcceptItem"):answer=="tentative"?QStringLiteral("TentativelyAcceptItem")
        :answer=="decline"?QStringLiteral("DeclineItem"):QString();
    if (element.isEmpty() || id.isEmpty()) return {};
    const auto words=text.trimmed();
    // One arg() for all: the comment may have a "%1" of its own. The body goes before the reference in the schema.
    return QStringLiteral(R"xml(<?xml version="1.0" encoding="utf-8"?>
      <s:Envelope xmlns:s="http://schemas.xmlsoap.org/soap/envelope/"
          xmlns:t="http://schemas.microsoft.com/exchange/services/2006/types"
          xmlns:m="http://schemas.microsoft.com/exchange/services/2006/messages">
        <s:Header><t:RequestServerVersion Version="Exchange2010_SP2"/></s:Header>
        <s:Body><m:CreateItem MessageDisposition="SendAndSaveCopy">
          <m:Items><t:%1>%2<t:ReferenceItemId Id="%3" ChangeKey="%4"/></t:%1></m:Items>
        </m:CreateItem></s:Body>
      </s:Envelope>)xml").arg(element,words.isEmpty()?QString():"<t:Body BodyType=\"Text\">"+words.toHtmlEscaped()+"</t:Body>",
                              id.toHtmlEscaped(),key.toHtmlEscaped()).toUtf8();
}

bool Calendar::created(const QByteArray &body,QString &error)
{
    QXmlStreamReader xml(body);
    QString code,reason;
    while (!xml.atEnd()) {
        if (xml.readNext()!=QXmlStreamReader::StartElement) continue;
        if (xml.name()==QLatin1String("ResponseCode")) code=xml.readElementText();
        else if (xml.name()==QLatin1String("MessageText")) reason=xml.readElementText();
    }
    error.clear();
    if (code=="NoError") return true;
    if (!code.isEmpty()) error="Exchange · "+(reason.isEmpty()?code:reason);
    return false;
}

QString Calendar::fault(const QByteArray &body)
{
    QXmlStreamReader xml(body);
    while (!xml.atEnd())
        if (xml.readNext()==QXmlStreamReader::StartElement && xml.name()==QLatin1String("faultstring"))
            return xml.readElementText().trimmed();
    return {};
}
