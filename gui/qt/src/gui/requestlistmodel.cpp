#include "requestlistmodel.h"

#include "rowsync.h"

int RequestListModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : int(m_rows.size());
}

QVariant RequestListModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() >= m_rows.size())
        return {};
    const Row &row = m_rows[index.row()];
    switch (role) {
    case RequestRole:
        return row.request;
    case AnsweringRole:
        return row.answering;
    }
    return {};
}

QHash<int, QByteArray> RequestListModel::roleNames() const
{
    return {{RequestRole, "request"}, {AnsweringRole, "answering"}};
}

void RequestListModel::update(const QList<Row> &rows)
{
    const qsizetype before = m_rows.size();
    syncRows(this, m_rows, rows);
    if (m_rows.size() != before)
        emit countChanged();
}
