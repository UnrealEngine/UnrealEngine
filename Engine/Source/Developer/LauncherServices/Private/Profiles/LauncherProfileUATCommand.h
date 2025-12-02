// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "ILauncherProfileUATCommand.h"
#include "ILauncherProfileAutomatedTest.h"
#include "Dom/JsonObject.h"

class FLauncherProfileUATCommand final : public ILauncherProfileUATCommand, public TSharedFromThis<FLauncherProfileUATCommand>
{
public:
	static const TCHAR* TypeName;

	FLauncherProfileUATCommand( const TCHAR* InInternalName ) 
		: InternalName(InInternalName)
	{
	}

	FLauncherProfileUATCommand(const FJsonObject& Object)
	{
		Load(Object);
	}

	virtual void SetUATCommand( const TCHAR* InUATCommand ) override
	{
		UATCommand = InUATCommand;
	}

	virtual const FString& GetUATCommand() const override
	{
		return UATCommand;
	}

	virtual void SetAdditionalCommandLine( const TCHAR* InAdditionalCommandLine ) override
	{
		AdditionalCommandLine = InAdditionalCommandLine;
	}
	virtual const FString& GetAdditionalCommandLine() const override
	{
		return AdditionalCommandLine;
	}

	virtual void SetEnabled( bool bInEnabled ) override
	{
		bEnabled = bInEnabled;
	}
	virtual bool IsEnabled() const override
	{
		return bEnabled;
	}

	virtual void SetOrder( int32 InOrder ) override
	{
		check(InOrder != 0);
		Order = InOrder;
	}
	virtual int32 GetOrder() const override
	{
		return Order;
	}

	virtual const TCHAR* GetInternalName() const override
	{
		return *InternalName;
	}

	virtual ILauncherProfileAutomatedTestPtr AsAutomatedTest() override
	{
		return nullptr;
	}


	virtual void Load(const FJsonObject& Object) override
	{
		InternalName          = Object.GetStringField(TEXT("InternalName"));
		UATCommand            = Object.GetStringField(TEXT("UATCommand"));
		AdditionalCommandLine = Object.GetStringField(TEXT("AdditionalCommandLine"));
		bEnabled              = Object.GetBoolField(TEXT("Enabled"));
		Order                 = Object.GetIntegerField(TEXT("Order"));
	}
	virtual void Save(TJsonWriter<>& Writer) override
	{
		Writer.WriteObjectStart();
		Writer.WriteValue(TEXT("Type"),                  TypeName);
		Writer.WriteValue(TEXT("InternalName"),          InternalName);
		Writer.WriteValue(TEXT("UATCommand"),            UATCommand);
		Writer.WriteValue(TEXT("AdditionalCommandLine"), AdditionalCommandLine);
		Writer.WriteValue(TEXT("Enabled"),               bEnabled);
		Writer.WriteValue(TEXT("Order"),                 Order);
		Writer.WriteObjectEnd();
	}


protected:
	FString UATCommand = TEXT("RunUnreal");
	FString AdditionalCommandLine;

	bool bEnabled = true;
	int32 Order = -100000; // negative order items will run before the main BuildCookRun, positive order items will run afterwards

	FString InternalName;
};


