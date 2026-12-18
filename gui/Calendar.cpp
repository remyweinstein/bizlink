// Exchange calendar for the portable Qt backends. GPLv2+
#include "Calendar.h"
#include <QCoreApplication>
#include <QXmlStreamReader>
#include <QRegularExpression>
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
                  <t:ExtendedFieldURI DistinguishedPropertySetId="PublicStrings" PropertyName="OnlineMeetingExternalLink" PropertyType="String"/>
                  <t:ExtendedFieldURI DistinguishedPropertySetId="PublicStrings" PropertyName="OnlineMeetingConfLink" PropertyType="String"/>
                </t:AdditionalProperties>
              </m:ItemShape>
              <m:CalendarView MaxEntriesReturned="400" StartDate="%1" EndDate="%2"/>
              <m:ParentFolderIds><t:DistinguishedFolderId Id="calendar"/></m:ParentFolderIds>
            </m:FindItem>
          </soap:Body>
        </soap:Envelope>)xml").arg(from.addDays(-7).startOfDay().toUTC().toString(Qt::ISODate),
            from.addDays(7).startOfDay().toUTC().toString(Qt::ISODate)).toUtf8();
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
