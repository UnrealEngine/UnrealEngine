// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "OplogFormat/OplogKeyEndCook.h"

#include "Serialization/CompactBinaryWriter.h"

void FOplogKeyEndCook::Save(FCbWriter& Writer) const
{
	if (!Files.IsEmpty())
	{
		Writer.BeginArray("files");
		for (const FFile& File : Files)
		{
			Writer.BeginObject();
			Writer << "id" << File.Id;
			if (File.Data.IsZero())
			{
				Writer << "data" << File.Data;
			}
			else
			{
				Writer.AddBinaryAttachment("data", File.Data);
			}
			Writer << "serverpath" << File.ServerPath;
			Writer << "clientpath" << File.ClientPath;
			Writer.EndObject();
		}
		Writer.EndArray();
	}

	Writer.BeginArray("meta");
	for (const FMeta& MetaChunk : Meta)
	{
		Writer.BeginObject();
		Writer << "id" << MetaChunk.Id;
		Writer << "name" << MetaChunk.Name;
		Writer.AddBinaryAttachment("data", MetaChunk.Data);
		Writer.EndObject();
	}
	Writer.EndArray();
}

bool FOplogKeyEndCook::TryLoad(FCbObjectView Object)
{
	Files.Reset();
	Meta.Reset();
	bool bOk = true;

	for (FCbFieldView FileField : Object["files"])
	{
		FCbObjectView FileObject = FileField.AsObjectView();
		bOk = !FileField.HasError() && bOk;

		FFile& File = Files.Emplace_GetRef();
		FCbFieldView IdField = FileObject["id"];
		File.Id = IdField.AsObjectId();
		bOk = !IdField.HasError() && bOk;
		FCbFieldView DataField = FileObject["data"];
		File.Data = DataField.AsHash();
		bOk = !DataField.HasError() && bOk;
		FCbFieldView ServerPathField = FileObject["serverpath"];
		File.ServerPath = FString(ServerPathField.AsString());
		bOk = !ServerPathField.HasError() && bOk;
		FCbFieldView ClientPathField = FileObject["clientpath"];
		File.ClientPath = FString(ClientPathField.AsString());
		bOk = !ClientPathField.HasError() && bOk;
	}

	FCbFieldView MetaArrayField = Object["meta"];
	bOk = MetaArrayField.IsArray() && bOk;
	for (FCbFieldView MetaField : MetaArrayField)
	{
		FCbObjectView MetaObject = MetaField.AsObjectView();
		bOk = !MetaField.HasError() && bOk;

		FMeta& MetaChunk = Meta.Emplace_GetRef();
		FCbFieldView IdField = MetaObject["id"];
		MetaChunk.Id = IdField.AsObjectId();
		bOk = !IdField.HasError() && bOk;
		FCbFieldView NameField = MetaObject["name"];
		MetaChunk.Name = FString(NameField.AsString());
		bOk = !NameField.HasError() && bOk;
		FCbFieldView DataField = MetaObject["data"];
		MetaChunk.Data = DataField.AsBinaryAttachment();
		bOk = !DataField.HasError() && bOk;
	}
	return bOk;
}
