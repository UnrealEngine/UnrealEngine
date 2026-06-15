// Copyright Epic Games, Inc. All Rights Reserved.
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
