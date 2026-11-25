// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CompileContext.h"

class FCompileContext final : public ICompileContext
{
public:
	explicit FCompileContext(ICompileSession& InSession);

	FCompileContext(const FCompileContext&) = delete;
	FCompileContext& operator=(const FCompileContext&) = delete;

	virtual ICompileFileSystem& GetFileSystem() override;

	virtual ICompileSession& GetSession() override;

private:
	ICompileSession& Session;
};
