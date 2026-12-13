 // #define POXML_DEBUG

#include "parser.h"
#include "gettextpoutils.h"
#include <stdlib.h>
#include <iostream>
#include <assert.h>
#include <utility>

#include <QFile>
#include <QList>
#include <QRegularExpression>
#include <QTextStream>

using namespace std;

static bool readBlock(po_message_t msg, void *data)
{
    if (po_message_is_obsolete(msg)) {
        return true;
    }

    MsgList *messages = (MsgList *)data;
    MsgBlock block;

    block.msgid = QString::fromUtf8(po_message_msgid(msg));
    block.msgid_plural = QString::fromUtf8(po_message_msgid_plural(msg));
    block.msgstr = QString::fromUtf8(po_message_msgstr(msg));
    block.comment = QString::fromUtf8(po_message_comments(msg));

    messages->push_front(block);

    return true;
}

QString translate(QString xml, const QString &orig, const QString &translation)
{
    QString prefix;
    while (xml.at(0) == QLatin1Char('<') && orig.at(0) != QLatin1Char('<')) {
        // a XML tag as prefix
        int index = xml.indexOf(QLatin1Char('>'));
        assert(index != -1);
        index++;
        while (xml.at(index) == QLatin1Char(' '))
            index++;
        prefix = prefix + xml.left(index);
        xml = xml.mid(index, xml.length());
    }

    int index = xml.indexOf(orig);
    if (index == -1) {
        qWarning("can't find\n%s\nin\n%s", qPrintable(orig), qPrintable(xml));
        exit(1);
    }
    if (!translation.isEmpty())
        xml.replace(index, orig.length(), translation);
    return prefix + xml;
}

int main( int argc, char **argv )
{
    if (argc != 3) {
        qWarning("usage: %s english-XML translated-PO", argv[0]);
        ::exit(1);
    }

    auto parsedEnglish = parseXML(argv[1]);
    if (!parsedEnglish) {
        return 1;
    }
    MsgList english = std::move(*parsedEnglish);
    MsgList translated;

    if (!readAndIteratePO(argv[2], &po_msg_handler_cerr,
                          true, readBlock, &translated)) {
        return 1;
    }

    QMap<QString, QString> translations;
    for (const MsgBlock &block : std::as_const(translated))
    {
        QString msgstr;
        const QString msgid = block.msgid;
        if (block.comment.indexOf(QStringLiteral("fuzzy")) < 0)
            msgstr = block.msgstr;

#ifdef POXML_DEBUG
        qDebug("inserting translations '%s' -> '%s'", qPrintable(msgid), qPrintable(msgstr));
#endif
        translations.insert(msgid, msgstr);
    }

    QFile xml(QFile::decodeName(argv[1]));
    if (!xml.open(QIODevice::ReadOnly)) {
        qWarning("Cannot open '%s': %s", qPrintable(xml.fileName()), qPrintable(xml.errorString()));
        return 1;
    }
    QTextStream ds(&xml);
    ds.setEncoding(QStringConverter::Utf8);
    QString xml_text = ds.readAll();
    xml.close();
    QString output;
    QTextStream ts(&output, QIODevice::WriteOnly);
    StructureParser::cleanupTags(xml_text);

    QList<int> line_offsets;
    line_offsets.append(0);
    int index = 0;
    while (true) {
        index = xml_text.indexOf(QLatin1Char('\n'), index) + 1;
        if (index <= 0)
            break;
        line_offsets.append(index);
    }

    int old_start_line = -1, old_start_col = -1;
    QString old_text;
    MsgList::Iterator old_it = english.end();

    for (MsgList::Iterator it = english.begin();
         it != english.end(); ++it)
    {
        BlockInfo bi = (*it).lines.first();
        int start_pos = line_offsets[bi.start_line - 1] + bi.start_col;
        if (!bi.end_line)
            continue;
        int end_pos = line_offsets[bi.end_line - 1] + bi.end_col - 1;

        (*it).start = start_pos;
        if (old_start_line == bi.start_line &&
            old_start_col == bi.start_col)
        {
            (*old_it).end = bi.offset;
            (*it).end = end_pos;
        } else {
            (*it).lines.first().offset = 0;
            (*it).end = 0;
        }

        old_start_line = bi.start_line;
        old_start_col = bi.start_col;
        old_it = it;
    }

    int old_pos = 0;

    for (MsgList::Iterator it = english.begin();
         it != english.end(); ++it)
    {
        BlockInfo bi = (*it).lines.first();
        int start_pos = line_offsets[bi.start_line - 1] + bi.start_col;
        if (!bi.end_line)
            continue;
        int end_pos = line_offsets[bi.end_line - 1] + bi.end_col - 1;

        QString xml = xml_text.mid(start_pos, end_pos - start_pos);
        int positionOfCommentStart = 0;
        while (true) {
            positionOfCommentStart = xml.indexOf(QStringLiteral("<!--"));
            if (positionOfCommentStart == -1)
                break;
            int end_index = positionOfCommentStart + 4;
            while (xml.at(end_index) != QLatin1Char('>') ||
                   xml.at(end_index-1) != QLatin1Char('-') ||
                   xml.at(end_index-2) != QLatin1Char('-'))
            {
                end_index++;
            }
            xml.remove(positionOfCommentStart, end_index + 1 - positionOfCommentStart);
        }
        StructureParser::descape(xml);

        QString descaped = StructureParser::descapeLiterals((*it).msgid);
        if (translations.contains(descaped))
            descaped = translations[descaped];

#ifdef POXML_DEBUG
        // assert(!descaped.isEmpty());
#endif

        if ((*it).msgid.at(0) == QLatin1Char('<') &&  StructureParser::isClosure((*it).msgid)) {
            // if the id starts with a tag, then we remembered the
            // correct line information and need to strip the target
            // now, so it fits
            int index = 0;
            while ((*it).msgid.at(index) != QLatin1Char('>'))
                index++;
            index++;
            while ((*it).msgid.at(index) == QLatin1Char(' '))
                index++;
            QString omsgid = (*it).msgid;
            (*it).msgid = (*it).msgid.mid(index);

            index = (*it).msgid.length() - 1;
            while ((*it).msgid.at(index) != QLatin1Char('<'))
                index--;

            (*it).msgid = (*it).msgid.left(index);

            if (!descaped.isEmpty()) {
                if (descaped.at(0) != QLatin1Char('<')) {
                    qWarning("the translation of '%s' doesn't start with a tag.", qPrintable(omsgid));
                    exit(1);
                }
                index = 0;
                while (index <= (int)descaped.length() && descaped.at(index) != QLatin1Char('>'))
                    index++;
                index++;
                while (descaped.at(index) == QLatin1Char(' '))
                    index++;
                descaped = descaped.mid(index);

                index = descaped.length() - 1;
                while (index >= 0 && descaped.at(index) != QLatin1Char('<'))
                    index--;

                descaped = descaped.left(index);
            }
        }

#ifdef POXML_DEBUG
        qDebug("english \"%s\" ORIG \"%s\" %d(%d-%d) %d(%d-%d) %d %d TRANS \"%s\" %d '%s'", qPrintable(xml), qPrintable((*it).msgid),
               start_pos, bi.start_line, bi.start_col,
               end_pos, bi.end_line, bi.end_col,
               (*it).lines.first().offset,
               (*it).end,
               qPrintable(translations[(*it).msgid]), (*it).end,
               qPrintable(descaped)
            );
#endif

        if ((*it).end) {
            if (!(*it).lines.first().offset && end_pos != old_pos) {
                assert(start_pos >= old_pos);
                ts << xml_text.mid(old_pos, start_pos - old_pos);
            }
            assert((*it).end >= bi.offset);
            ts << translate(xml.mid(bi.offset, (*it).end - bi.offset),
                            (*it).msgid, descaped);
            old_pos = end_pos;
        } else {
            if (start_pos != old_pos) {
                if (start_pos < old_pos) {
                    qDebug("so far: '%s'", qPrintable(output));
                }
                assert(start_pos > old_pos);
                ts << xml_text.mid(old_pos, start_pos - old_pos);
            }
            old_pos = end_pos;
            ts << translate(xml,
                            (*it).msgid, descaped);
        }
    }

    ts << xml_text.mid(old_pos);

    output.remove(QRegularExpression(QStringLiteral("<trans_comment\\s*>")));
    output.remove(QRegularExpression(QStringLiteral("</trans_comment\\s*>")));

    StructureParser::removeEmptyTags(output);

    index = 0;
    while (true) {
        index = output.indexOf(QRegularExpression(QStringLiteral(">[^\n]")), index );
        if ( index == -1 )
            break;
        if ( output.at( index - 1 ) == QLatin1Char('/') || output.at( index - 1 ) == QLatin1Char('-') ||
             output.at( index - 1 ) == QLatin1Char(']') || output.at( index - 1 ) == QLatin1Char('?') )
            index = index + 1;
        else {
            output.replace( index, 1, QStringLiteral("\n>") );
            index = index + 2;
        }
    }
    output = StructureParser::descapeLiterals(output);

    cout << output.toUtf8().data();
    return 0;
}
