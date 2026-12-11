// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "OplogFormat/OplogAttachment.h"

#include "Serialization/CompactBinaryWriter.h"

FCbObject FOplogAttachment::SaveToObject() const
{
	FCbWriter Writer;
	Writer.BeginObject();
	Save(Writer);
	Writer.EndObject();
	return Writer.Save().AsObject();
}
