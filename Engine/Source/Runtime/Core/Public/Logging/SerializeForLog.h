// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Concepts/Insertable.h"
#include "Serialization/CompactBinaryWriter.h"
#include "Templates/Models.h"
#include "Templates/Requires.h"

namespace UE
{

/**
 * Serializes the value to be used in a log message.
 *
 * Overload this when the log behavior needs to differ from general serialization to compact binary.
 *
 * There are three ways to perform custom formatting for values that are serialized as an object:
 * 1. Add a $text field that is a string with the exact text to display.
 * 2. Add a $format field that is a format string that may reference fields of the object and their sub-objects.
 * 3. Add a $locformat field that is a localized format string that may reference fields of the object and their
 *    sub-objects. The namespace and key must be included in $locns and $lockey string fields. Serialize FText
 *    to the writer using SerializeLogFormat().
 *
 * Arrays and objects without custom formatting are converted to JSON.
 */
template <CInsertableInto<FCbWriter&> ValueType>
inline void SerializeForLog(FCbWriter& Writer, ValueType&& Value)
{
	Writer << (ValueType&&)Value;
}

/** Describes a type that can be serialized for use in a log message. */
struct CSerializableForLog
{
	template <typename ValueType>
	auto Requires(FCbWriter& Writer, ValueType&& Value) -> decltype(
		SerializeForLog(Writer, (ValueType&&)Value)
	);
};

/** Wrapper to support calling SerializeForLog with ADL from within an overload of SerializeForLog. */
template <typename ValueType UE_REQUIRES(TModels_V<CSerializableForLog, ValueType>)>
inline void CallSerializeForLog(FCbWriter& Writer, ValueType&& Value)
{
	SerializeForLog(Writer, (ValueType&&)Value);
}

} // UE
