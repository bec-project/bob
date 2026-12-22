#pragma once

#include <QAbstractListModel>
#include <QQmlEngine>
#include <QVariantMap>

// The open chat's permission requests or its questions, oldest first. A request has the same row
// until it is answered, so its card keeps what the user chose and typed while others come and go.
class RequestListModel : public QAbstractListModel
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Chat provides the requests")
    Q_PROPERTY(int count READ count NOTIFY countChanged)

public:
    enum Role { RequestRole = Qt::UserRole + 1, AnsweringRole };

    struct Row
    {
        QString id;
        QVariantMap request;
        // the user's answer is on its way to OpenCode
        bool answering = false;

        bool operator==(const Row &other) const
        {
            return id == other.id && request == other.request && answering == other.answering;
        }
    };

    using QAbstractListModel::QAbstractListModel;

    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;
    int count() const { return int(m_rows.size()); }

    void update(const QList<Row> &rows);

signals:
    void countChanged();

private:
    template <typename M, typename R>
    friend void syncRows(M *model, QList<R> &rows, const QList<R> &next);

    QList<Row> m_rows;
};
