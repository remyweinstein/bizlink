// Same automatic receipt rules as SfbKit. GPLv2+
#pragma once
#include <QtGlobal>

namespace FilePolicy {
constexpr bool acceptsAutomatically(bool contact, qint64 bytes)
{
    return contact && bytes > 0 && bytes <= 100 * 1024 * 1024;
}
}
