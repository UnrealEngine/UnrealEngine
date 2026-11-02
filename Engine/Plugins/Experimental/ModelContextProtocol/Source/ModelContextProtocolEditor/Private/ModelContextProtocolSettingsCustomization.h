// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "IDetailCustomization.h"
#include "Misc/Optional.h"
#include "ModelContextProtocolClientConfig.h"
#include "ModelContextProtocolSettings.h"

class IDetailLayoutBuilder;

class FModelContextProtocolSettingsCustomization final : public IDetailCustomization
{
public:
	struct FClientConfigurationConnection
	{
		uint32 Port = 0;
		FString UrlPath;
	};

	static MODELCONTEXTPROTOCOLEDITOR_API TSharedRef<IDetailCustomization> MakeInstance();
	static MODELCONTEXTPROTOCOLEDITOR_API TOptional<EModelContextProtocolClient> ResolveClientSelection(EModelContextProtocolClientSelection ClientSelection);
	static MODELCONTEXTPROTOCOLEDITOR_API FClientConfigurationConnection ResolveClientConfigurationConnection(const TOptional<FClientConfigurationConnection>& ActiveConnection, uint32 ConfiguredPort, const FString& ConfiguredUrlPath);
	static MODELCONTEXTPROTOCOLEDITOR_API FText GetServerActionText(bool bIsServerRunning);

	//~ Begin IDetailCustomization interface
	virtual MODELCONTEXTPROTOCOLEDITOR_API void CustomizeDetails(IDetailLayoutBuilder& DetailBuilder) override;
	//~ End IDetailCustomization interface
};
