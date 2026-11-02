// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Templates/SharedPointer.h"
#include "Templates/ValueOrError.h"

#define UE_API MODELCONTEXTPROTOCOL_API

struct FModelContextProtocolResource;
struct FModelContextProtocolResourceDescriptorList;

/**
 * Abstract interface for exposing MCP (Anthropic's Model Context Protocol) resources.
 * 
 * Resource providers must be registered via IModelContextProtocolModule::GetChecked().AddResourceProvider(MyProvider)
 *
 * @see https://modelcontextprotocol.io/specification/2025-06-18/server/resources
 */
struct IModelContextProtocolResourceProvider : TSharedFromThis<IModelContextProtocolResourceProvider>
{
	UE_API virtual ~IModelContextProtocolResourceProvider();
	
	/** List all resources this provider currently advertises. */
	virtual void ListResources(FModelContextProtocolResourceDescriptorList& OutResourceDescriptors) const = 0;

	/** Override for resources this provider owns but does not advertise. The default checks listed descriptors. */
	UE_API virtual bool CanReadResource(const FString& Uri) const;

	/** Read a resource or return an error message. */
	virtual TValueOrError<FModelContextProtocolResource, FString> ReadResource(const FString& Uri) const = 0;
};

#undef UE_API
