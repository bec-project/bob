#include "sessionlistmodel.h"

#include "rowsync.h"

int SessionListModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : int(m_rows.size());
}

QVariant SessionListModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() >= m_rows.size())
        return {};
    const Row &row = m_rows[index.row()];
    switch (role) {
    case IdRole:
        return row.id;
    case TitleRole:
        return row.title;
    case UpdatedRole:
        return row.updated;
    case GroupRole:
        return row.group;
    case BusyRole:
        return row.busy;
    case WaitingRole:
        return row.waiting;
    }
    return {};
}

QHash<int, QByteArray> SessionListModel::roleNames() const
{
    return {{IdRole, "sessionId"}, {TitleRole, "title"},  {UpdatedRole, "updated"},
            {GroupRole, "group"},  {BusyRole, "busy"},     {WaitingRole, "waiting"}};
}

void SessionListModel::setQuery(const QString &query)
{
    if (query == m_query)
        return;
    m_query = query;
    emit queryChanged();
    // another list: the view starts at its top
    beginResetModel();
    m_rows = matching();
    endResetModel();
    emit countChanged();
}

void SessionListModel::update(const QList<Row> &all)
{
    m_all = all;
    const qsizetype before = m_rows.size();
    syncRows(this, m_rows, matching());
    if (m_rows.size() != before)
        emit countChanged();
}

QList<SessionListModel::Row> SessionListModel::matching() const
{
    const QString needle = m_query.trimmed();
    QList<Row> rows;
    for (const Row &row : m_all) {
        if (needle.isEmpty() || row.title.contains(needle, Qt::CaseInsensitive))
            rows << row;
    }
    return rows;
}
