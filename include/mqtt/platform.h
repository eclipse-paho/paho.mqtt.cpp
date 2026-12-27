/////////////////////////////////////////////////////////////////////////////
/// @file platform.h
/// Paho MQTT platform-specific code
/// @date Nov 19, 2023
/// @author Frank Pagliughi
/////////////////////////////////////////////////////////////////////////////

/*******************************************************************************
 * Copyright (c) 2023 Frank Pagliughi <fpagliughi@mindspring.com>
 *
 * All rights reserved. This program and the accompanying materials
 * are made available under the terms of the Eclipse Public License v2.0
 * and Eclipse Distribution License v1.0 which accompany this distribution.
 *
 * The Eclipse Public License is available at
 *    http://www.eclipse.org/legal/epl-v20.html
 * and the Eclipse Distribution License is available at
 *   http://www.eclipse.org/org/documents/edl-v10.php.
 *
 * Contributors:
 *    Frank Pagliughi - initial implementation and documentation
 *******************************************************************************/

#ifndef __mqtt_platform_h
#define __mqtt_platform_h

#include "mqtt/export.h"

// Whether RTTI is enabled in the compiler. Features that need it, like
// property::value_type_id(), are left out when it's turned off, such as
// with -fno-rtti (GCC, Clang) or /GR- (MSVC).
#if defined(__cpp_rtti) || defined(__GXX_RTTI) || defined(_CPPRTTI)
    #define PAHO_MQTTPP_HAS_RTTI 1
#else
    #define PAHO_MQTTPP_HAS_RTTI 0
#endif

#endif  // __mqtt_platform_h
