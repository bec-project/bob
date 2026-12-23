#pragma once

#include <QAbstractListModel>
#include <QList>
#include <QSet>

// Turns the rows of a list model into `next`. Rows are told apart by their `id`, and the views hear
// of each one that went, moved, came or changed: they keep their place, and a delegate keeps what
// the user does in it. The model names this function as a friend.
template <typename Model, typename Row>
void syncRows(Model *model, QList<Row> &rows, const QList<Row> &next)
{
    QSet<QString> ids;
    for (const Row &row : next)
        ids.insert(row.id);
    for (qsizetype i = rows.size() - 1; i >= 0; --i) {
        if (ids.contains(rows[i].id))
            continue;
        model->beginRemoveRows({}, int(i), int(i));
        rows.removeAt(i);
        model->endRemoveRows();
    }
    for (qsizetype i = 0; i < next.size(); ++i) {
        qsizetype from = i;
        while (from < rows.size() && rows[from].id != next[i].id)
            ++from;
        if (from == rows.size()) {
            model->beginInsertRows({}, int(i), int(i));
            rows.insert(i, next[i]);
            model->endInsertRows();
            continue;
        }
        if (from != i) {
            model->beginMoveRows({}, int(from), int(from), {}, int(i));
            rows.move(from, i);
            model->endMoveRows();
        }
        if (!(rows[i] == next[i])) {
            rows[i] = next[i];
            emit model->dataChanged(model->index(int(i)), model->index(int(i)));
        }
    }
}
