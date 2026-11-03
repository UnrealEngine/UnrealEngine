// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "IModelContextProtocolTool.h"

#define DECLARE_UNREALCANVAS_MCP_TOOL(ClassName, ToolName) \
	struct ClassName : public IModelContextProtocolTool \
	{ \
		virtual FString GetName() const override { return TEXT(ToolName); } \
		virtual FString GetDescription() const override; \
		virtual TSharedPtr<FJsonObject> GetInputJsonSchema() const override; \
		virtual FModelContextProtocolToolResult Run(const TSharedPtr<FJsonObject>& Params) override; \
	}
