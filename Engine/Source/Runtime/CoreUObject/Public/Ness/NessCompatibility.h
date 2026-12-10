// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "UObject/CppClassTypeTraits.h"

/**
 * Marks a class whose own Serialize implementation can be bypassed for persistence because it adds no data or required
 * save/load behavior beyond the properties of the class, see WithNessCompatibleSerializer in TCppClassTypeTraitsBase.
 * Use at file scope after the class definition, ended with a semicolon and followed by a comment giving the reason the
 * Serialize is compatible.
 * A class with a Ness custom binding does not need the mark, Ness checks for the binding first.
 *
 * The mark is only valid for data saved with the latest version of the class's Serialize implementation. A Serialize
 * whose only extra work upgrades data saved with an older version can be marked: that data still loads through the
 * legacy path, which runs the upgrade, and a Ness load never runs it.
 *
 * The mark is temporary: it exists only for the ongoing conversion of classes to Ness and is deleted together with the
 * Serialize function it describes. Do not rely on it for anything else.
 */
#define UE_NESS_MARK_COMPATIBLE_SERIALIZER(ClassName) \
	template<> \
	struct TCppClassTypeTraits<ClassName> : public TCppClassTypeTraitsBase<ClassName> \
	{ \
		enum \
		{ \
			WithNessCompatibleSerializer = true \
		}; \
	}
