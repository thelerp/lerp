#pragma once

#if defined(LERP_ENABLE_QML)
#include <QtQml/qqmlregistration.h>
#else
#ifndef QML_ELEMENT
#define QML_ELEMENT
#endif
#ifndef QML_SINGLETON
#define QML_SINGLETON
#endif
#ifndef QML_UNCREATABLE
#define QML_UNCREATABLE(reason)
#endif
#endif
