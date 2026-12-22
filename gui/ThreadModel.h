#pragma once
#include <QAbstractListModel>
#include <QVariantList>

// Messages of the open chat. sync() changes only the rows that differ, so the
// view keeps its delegates (and loaded pictures) when a message is added or updated.
class ThreadModel : public QAbstractListModel {
    Q_OBJECT
    Q_PROPERTY(int count READ count NOTIFY countChanged)
public:
    using QAbstractListModel::QAbstractListModel;
    int count() const { return int(rows.size()); }
    int rowCount(const QModelIndex &parent = {}) const override { return parent.isValid() ? 0 : count(); }
    QVariant data(const QModelIndex &index, int role) const override
    {
        if (!index.isValid() || index.row() >= rows.size() || role != Qt::UserRole) return {};
        return rows.at(index.row());
    }
    QHash<int, QByteArray> roleNames() const override { return {{Qt::UserRole, "message"}}; }
    Q_INVOKABLE QVariantMap get(int row) const { return row >= 0 && row < rows.size() ? rows.at(row).toMap() : QVariantMap{}; }
    Q_INVOKABLE void sync(const QVariantList &next, bool reset)
    {
        const auto before = rows.size();
        // A full history drops its oldest message for each new one: the count stays,
        // the last message tells.
        const auto date = [](const QVariant &row) { return row.toMap().value("date"); };
        const bool fresh = !next.isEmpty() && (rows.isEmpty() || date(next.last()) != date(rows.last()));
        if (reset) {
            beginResetModel();
            rows = next;
            endResetModel();
        } else {
            if (!rows.isEmpty() && !next.isEmpty() && date(next.first()).isValid() && date(rows.first()) != date(next.first())) {
                qsizetype dropped = 1;
                while (dropped < rows.size() && date(rows.at(dropped)) != date(next.first())) ++dropped;
                if (dropped < rows.size()) {
                    beginRemoveRows({}, 0, int(dropped - 1));
                    rows.remove(0, dropped);
                    endRemoveRows();
                }
            }
            const auto common = qMin(rows.size(), next.size());
            for (qsizetype i = 0; i < common; ++i)
                if (rows.at(i) != next.at(i)) {
                    rows[i] = next.at(i);
                    Q_EMIT dataChanged(index(int(i)), index(int(i)), {Qt::UserRole});
                }
            if (next.size() > rows.size()) {
                beginInsertRows({}, int(rows.size()), int(next.size() - 1));
                for (auto i = rows.size(); i < next.size(); ++i) rows.append(next.at(i));
                endInsertRows();
            } else if (next.size() < rows.size()) {
                beginRemoveRows({}, int(next.size()), int(rows.size() - 1));
                rows.resize(next.size());
                endRemoveRows();
            }
        }
        if (rows.size() != before) Q_EMIT countChanged();
        if (fresh) Q_EMIT arrived();
    }
Q_SIGNALS:
    void countChanged();
    void arrived();   // a new last row
private:
    QVariantList rows;
};
