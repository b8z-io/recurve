// The outputs and microphones a sweep can use.
#pragma once

#include <QVariantList>

struct AudioDevices {
    QVariantList outputs; // maps with name and description
    QVariantList microphones;
    QString current; // the output music plays through now, or empty
};

AudioDevices audioDevices();
