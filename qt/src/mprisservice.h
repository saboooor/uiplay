#pragma once

#include <QObject>
#include <QVariantMap>

class AppController;
class MprisPlayerAdaptor;

class MprisService final : public QObject
{
    Q_OBJECT
public:
    explicit MprisService(AppController *controller, QObject *parent = nullptr);
    static void raiseExistingPlayer();
    void notifyProperties();

private:
    MprisPlayerAdaptor *m_player;
    QVariantMap m_properties;
};
