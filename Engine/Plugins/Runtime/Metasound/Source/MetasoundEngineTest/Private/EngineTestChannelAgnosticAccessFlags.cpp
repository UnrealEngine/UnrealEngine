// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITORONLY_DATA

#include "Algo/AnyOf.h"
#include "MetasoundAssetKey.h"
#include "MetasoundAssetManager.h"
#include "MetasoundChannelAgnosticType.h"
#include "MetasoundFrontendQuery.h"
#include "MetasoundFrontendSearchEngine.h"
#include "MetasoundPolymorphic.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FChannelAgnosticAccessFlagsTest,
	"Audio.Metasound.Cat.AccessFlags",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FChannelAgnosticAccessFlagsTest::RunTest(const FString&)
{
	using namespace Metasound;
	using namespace Metasound::Frontend;

	// An unflagged CAT node would show in the add menus and editor scripting search.
	auto IsCat = [](const FMetaSoundClassVertexInfo& Vertex)
	{
		PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
		return IsCastable(Vertex.TypeName, FChannelAgnosticType::GetRegisteredTypeName());
		PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS
	};

	int32 NumCatClasses = 0;
	for (const FMetaSoundClassInfo& ClassInfo : ISearchEngine::Get().FindAllClasses(ISearchEngine::EResultVersion::Highest))
	{
		// Asset classes take their flags from the asset, not from code.
		if (ClassInfo.ClassType != EMetasoundFrontendClassType::External
			|| IMetaSoundAssetManager::GetChecked().FindAssetPath(FMetaSoundAssetKey(ClassInfo.ToRegistryKey())).IsValid())
		{
			continue;
		}

		if (Algo::AnyOf(ClassInfo.InterfaceInfo.Inputs, IsCat) || Algo::AnyOf(ClassInfo.InterfaceInfo.Outputs, IsCat))
		{
			++NumCatClasses;
			TestTrue(FString::Printf(TEXT("%s is flagged Experimental or Hidden"), *ClassInfo.ClassName.ToString()),
				EnumHasAnyFlags(ClassInfo.AccessFlags, EMetasoundFrontendClassAccessFlags::Experimental | EMetasoundFrontendClassAccessFlags::Hidden));
		}
	}

	TestTrue(TEXT("Found CAT node classes"), NumCatClasses > 0);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITORONLY_DATA
