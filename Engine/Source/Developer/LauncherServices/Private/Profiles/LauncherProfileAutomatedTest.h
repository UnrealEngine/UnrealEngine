// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "ILauncherProfileAutomatedTest.h"
#include "Dom/JsonObject.h"

class FLauncherProfileAutomatedTest final : public ILauncherProfileAutomatedTest, public TSharedFromThis<FLauncherProfileAutomatedTest>
{
public:
	static const TCHAR* TypeName;

	FLauncherProfileAutomatedTest( const TCHAR* InInternalName ) 
		: InternalName(InInternalName)
	{
	}

	FLauncherProfileAutomatedTest(const FJsonObject& Object)
	{
		Load(Object);
	}

	//UE_DEPRECATED(5.8, "please use the Json Save/Load API") - confuses linux build which thinks the entire class is deprecated
	FLauncherProfileAutomatedTest( FArchive& Archive )
	{
		PRAGMA_DISABLE_DEPRECATION_WARNINGS
		Serialize(Archive);
		PRAGMA_ENABLE_DEPRECATION_WARNINGS
	}

	virtual void SetUATCommand( const TCHAR* InUATCommand ) override
	{
		UATCommand = InUATCommand;
	}

	virtual const FString& GetUATCommand() const override
	{
		return UATCommand;
	}

	virtual void SetTests( const TCHAR* InTests ) override
	{
		Tests = InTests;
	}
	virtual const FString& GetTests() const override
	{
		return Tests;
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
		return AsShared().ToSharedPtr();
	}


	virtual void Load(const FJsonObject& Object) override
	{
		InternalName          = Object.GetStringField(TEXT("InternalName"));
		UATCommand            = Object.GetStringField(TEXT("UATCommand"));
		Tests                 = Object.GetStringField(TEXT("Tests"));
		AdditionalCommandLine = Object.GetStringField(TEXT("AdditionalCommandLine"));
		bEnabled              = Object.GetBoolField(TEXT("Enabled"));
		Order                 = Object.GetIntegerField(TEXT("Order"));
		Order = FMath::Max(1, Order);
	}
	virtual void Save(TJsonWriter<>& Writer) override
	{
		Writer.WriteObjectStart();
		Writer.WriteValue(TEXT("Type"),                  TypeName);
		Writer.WriteValue(TEXT("InternalName"),          InternalName);
		Writer.WriteValue(TEXT("UATCommand"),            UATCommand);
		Writer.WriteValue(TEXT("Tests"),                 Tests);
		Writer.WriteValue(TEXT("AdditionalCommandLine"), AdditionalCommandLine);
		Writer.WriteValue(TEXT("Enabled"),               bEnabled);
		Writer.WriteValue(TEXT("Order"),                 Order);
		Writer.WriteObjectEnd();
	}

	UE_DEPRECATED(5.8, "please use the Json Save/Load API")
	virtual void Serialize( FArchive& Archive ) override final
	{
		Archive << InternalName
				<< UATCommand
				<< Tests
				<< AdditionalCommandLine
				<< bEnabled
				<< Order
		;
	}


protected:
	FString UATCommand = TEXT("RunUnreal");
	FString Tests; //-Test=xxx,yyy
	FString AdditionalCommandLine;

	bool bEnabled = true;
	int32 Order = 1; // longer tests should generally have a higher order

	FString InternalName;
};


