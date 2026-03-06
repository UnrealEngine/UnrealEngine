// Copyright Epic Games, Inc. All Rights Reserved.

#include "NetworkAutomationTest.h"
#include "NetworkAutomationTestMacros.h"
#include "Containers/Set.h"
#include "Iris/Config/IrisDynamicConfig.h"
#include "Iris/Config/IrisDynamicConfig.h"
#include "Tests/ReplicationSystem/ReplicationSystemTestFixture.h"
#include "Templates/UnrealTemplate.h"

namespace UE::Net::Private
{

class FTestDynamicConfigFixture : public FReplicationSystemTestFixture
{
protected:
	virtual void SetUp() override
	{
		FReplicationSystemTestFixture::SetUp();

		FIrisDynamicConfig::OnIrisDynamicConfigChange().AddRaw(this, &FTestDynamicConfigFixture::OnDynamicConfigChange);
	}

	virtual void TearDown() override
	{
		FIrisDynamicConfig::OnIrisDynamicConfigChange().RemoveAll(this);

		FReplicationSystemTestFixture::TearDown();

		OnDynamicConfigChangeModifiedSections.Reset();
	}


	void OnDynamicConfigChange(const TSet<FString>& ModifiedSections)
	{
		++DynamicConfigChangeCounter;
		OnDynamicConfigChangeModifiedSections = ModifiedSections;
	}

	const TSet<FString>& GetModifiedSections() const
	{
		return OnDynamicConfigChangeModifiedSections;
	}

	TSet<FString> GetAndClearModifiedSections() 
	{
		TSet<FString> ModifiedSections = MoveTemp(OnDynamicConfigChangeModifiedSections);
		OnDynamicConfigChangeModifiedSections = TSet<FString>();
		return ModifiedSections;
	}

	unsigned GetDynamicConfigChangeCounter() const
	{
		return DynamicConfigChangeCounter;
	}

protected:
	// This helper class keeps track of registered configs so that they're always properly unregistered, even when a test fails.
	class FScopedConfigRegistrar
	{
	public:
		~FScopedConfigRegistrar()
		{
			for (FName ConfigName : RegisteredConfigs)
			{
				FIrisDynamicConfig::UnregisterDynamicConfig(ConfigName);
			}
		}

		void RegisterDynamicConfig(FName UniqueConfigName, const FString& FilePath)
		{
			RegisteredConfigs.Add(UniqueConfigName);
			FIrisDynamicConfig::RegisterDynamicConfig(UniqueConfigName, FilePath);
		}

		void RegisterDynamicConfigBuffer(FName UniqueConfigName, const FString& VirtualFilePath, const FString& ConfigContents)
		{
			RegisteredConfigs.Add(UniqueConfigName);
			FIrisDynamicConfig::RegisterDynamicConfigBuffer(UniqueConfigName, VirtualFilePath, ConfigContents);
		}

		void RegisterDynamicConfigBuffer(FName UniqueConfigName, const FString& VirtualFilePath, FUtf8StringView ConfigContents)
		{
			RegisteredConfigs.Add(UniqueConfigName);
			FIrisDynamicConfig::RegisterDynamicConfigBuffer(UniqueConfigName, VirtualFilePath, ConfigContents);
		}

		void UnregisterDynamicConfig(FName UniqueConfigName)
		{
			RegisteredConfigs.Remove(UniqueConfigName);
			FIrisDynamicConfig::UnregisterDynamicConfig(UniqueConfigName);
		}

	private:
		TSet<FName, DefaultKeyFuncs<FName>, TInlineSetAllocator<8>> RegisteredConfigs;
	};

private:
	// The set is cleared when the config system broadcasts a change
	TSet<FString> OnDynamicConfigChangeModifiedSections;
	unsigned DynamicConfigChangeCounter = 0;
};

UE_NET_TEST_FIXTURE(FTestDynamicConfigFixture, CanRegisterDynamicConfigBuffer)
{
	FScopedConfigRegistrar Registrar;
	Registrar.RegisterDynamicConfigBuffer(FName("TestDynamicConfig"), "TestDynamicConfig/Iris/Iris.ini", UTF8TEXTVIEW("[SectionName]"));

	const TSet<FString>& ModifiedSections = GetModifiedSections();
	UE_NET_ASSERT_EQ(ModifiedSections.Num(), 1);
	UE_NET_ASSERT_NE(ModifiedSections.Find("SectionName"), nullptr);
}

UE_NET_TEST_FIXTURE(FTestDynamicConfigFixture, RegisteringEmptyDynamicConfigIsNotBroadcasted)
{
	FScopedConfigRegistrar Registrar;

	const unsigned OldCounter = GetDynamicConfigChangeCounter();
	Registrar.RegisterDynamicConfigBuffer(FName("TestDynamicConfig1"), "TestDynamicConfig/Iris/Iris1.ini", UTF8TEXTVIEW(""));
	UE_NET_ASSERT_EQ(GetDynamicConfigChangeCounter(), OldCounter);

	Registrar.RegisterDynamicConfigBuffer(FName("TestDynamicConfig2"), "TestDynamicConfig/Iris/Iris2.ini", FString());
	UE_NET_ASSERT_EQ(GetDynamicConfigChangeCounter(), OldCounter);
}

UE_NET_TEST_FIXTURE(FTestDynamicConfigFixture, CanUnregisterDynamicConfigBuffer)
{
	FScopedConfigRegistrar Registrar;

	Registrar.RegisterDynamicConfigBuffer(FName("TestDynamicConfig"), "TestDynamicConfig/Iris/Iris.ini", UTF8TEXTVIEW("[SectionName]"));

	GetAndClearModifiedSections();

	Registrar.UnregisterDynamicConfig(FName("TestDynamicConfig"));
	const TSet<FString>& ModifiedSections = GetModifiedSections();
	UE_NET_ASSERT_EQ(ModifiedSections.Num(), 1);
	UE_NET_ASSERT_NE(ModifiedSections.Find("SectionName"), nullptr);
}

UE_NET_TEST_FIXTURE(FTestDynamicConfigFixture, CanRegisterAndUnregisterDynamicConfigsInDifferentOrder)
{
	FScopedConfigRegistrar Registrar;

	Registrar.RegisterDynamicConfigBuffer(FName("TestDynamicConfig1"), "TestDynamicConfig/Iris/Iris1.ini", UTF8TEXTVIEW("[SectionName1]"));
	Registrar.RegisterDynamicConfigBuffer(FName("TestDynamicConfig2"), "TestDynamicConfig/Iris/Iris2.ini", UTF8TEXTVIEW("[SectionName2]"));

	GetAndClearModifiedSections();

	Registrar.UnregisterDynamicConfig(FName("TestDynamicConfig2"));
	const TSet<FString>& ModifiedSections1 = GetModifiedSections();
	UE_NET_ASSERT_EQ(ModifiedSections1.Num(), 1);
	UE_NET_ASSERT_NE(ModifiedSections1.Find("SectionName2"), nullptr);

	Registrar.UnregisterDynamicConfig(FName("TestDynamicConfig1"));
	const TSet<FString>& ModifiedSections2 = GetModifiedSections();
	UE_NET_ASSERT_EQ(ModifiedSections2.Num(), 1);
	UE_NET_ASSERT_NE(ModifiedSections2.Find("SectionName1"), nullptr);
}

UE_NET_TEST_FIXTURE(FTestDynamicConfigFixture, CanRegisterAndUnregisterConfigsWithOverlappingSectionsInDifferentOrder)
{
	FScopedConfigRegistrar Registrar;

	Registrar.RegisterDynamicConfigBuffer(FName("TestDynamicConfig1"), "TestDynamicConfig/Iris/Iris1.ini", UTF8TEXTVIEW("[SectionName1]\n; Hello\n[SectionName3]\n; World"));
	Registrar.RegisterDynamicConfigBuffer(FName("TestDynamicConfig2"), "TestDynamicConfig/Iris/Iris2.ini", UTF8TEXTVIEW("[SectionName3]\n; Hello\n[SectionName2]\n; World"));

	GetAndClearModifiedSections();

	Registrar.UnregisterDynamicConfig(FName("TestDynamicConfig2"));
	const TSet<FString>& ModifiedSections1 = GetModifiedSections();
	UE_NET_ASSERT_EQ(ModifiedSections1.Num(), 2);
	UE_NET_ASSERT_NE(ModifiedSections1.Find("SectionName2"), nullptr);
	UE_NET_ASSERT_NE(ModifiedSections1.Find("SectionName3"), nullptr);

	Registrar.UnregisterDynamicConfig(FName("TestDynamicConfig1"));
	const TSet<FString>& ModifiedSections2 = GetModifiedSections();
	UE_NET_ASSERT_EQ(ModifiedSections2.Num(), 2);
	UE_NET_ASSERT_NE(ModifiedSections2.Find("SectionName1"), nullptr);
	UE_NET_ASSERT_NE(ModifiedSections2.Find("SectionName3"), nullptr);
}

UE_NET_TEST_FIXTURE(FTestDynamicConfigFixture, CanRetrieveSectionConfig)
{
	FScopedConfigRegistrar Registrar;

	Registrar.RegisterDynamicConfigBuffer(FName("TestDynamicConfig"), "TestDynamicConfig/Iris/Iris.ini", UTF8TEXTVIEW("[SectionName]\nKey1=Value\nKey2=Value"));

	TArray<FString> KeyValuePairsArray;
	FIrisDynamicConfig::GetSection(TEXT("SectionName"), KeyValuePairsArray);

	TSet<FString> KeyValuePairsSet(KeyValuePairsArray);
	UE_NET_ASSERT_EQ(KeyValuePairsSet.Num(), 2);

	UE_NET_ASSERT_NE(KeyValuePairsSet.Find("Key1=Value"), nullptr); 
	UE_NET_ASSERT_NE(KeyValuePairsSet.Find("Key2=Value"), nullptr); 
}

UE_NET_TEST_FIXTURE(FTestDynamicConfigFixture, CanRetrieveSectionConfigMulti)
{
	FScopedConfigRegistrar Registrar;

	// Register multiple configs for the same section
	Registrar.RegisterDynamicConfigBuffer(FName("TestDynamicConfig1"), "TestDynamicConfig/Iris/Iris1.ini", UTF8TEXTVIEW("[SectionName]\nKey1=Value\nKey2=Value"));
	Registrar.RegisterDynamicConfigBuffer(FName("TestDynamicConfig2"), "TestDynamicConfig/Iris/Iris2.ini", UTF8TEXTVIEW("[SectionName]\nKey3=Value\nKey4=Value"));

	TArray<FString> KeyValuePairsArray;
	FIrisDynamicConfig::GetSection(TEXT("SectionName"), KeyValuePairsArray);

	TSet<FString> KeyValuePairsSet(KeyValuePairsArray);
	UE_NET_ASSERT_EQ(KeyValuePairsSet.Num(), 4);

	UE_NET_ASSERT_NE(KeyValuePairsSet.Find("Key1=Value"), nullptr); 
	UE_NET_ASSERT_NE(KeyValuePairsSet.Find("Key2=Value"), nullptr); 
	UE_NET_ASSERT_NE(KeyValuePairsSet.Find("Key3=Value"), nullptr); 
	UE_NET_ASSERT_NE(KeyValuePairsSet.Find("Key4=Value"), nullptr); 
}

}
