// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

struct FVniBlockWriter;

class IFileWriter
{
public:
	virtual void CommitOutput() = 0;

	virtual bool HasHeader() const = 0;
	virtual bool HasBody() const = 0;
	virtual FVniBlockWriter& GetCurrentHWriter() = 0;
	virtual FVniBlockWriter& GetCurrentCppWriter() = 0;
};
