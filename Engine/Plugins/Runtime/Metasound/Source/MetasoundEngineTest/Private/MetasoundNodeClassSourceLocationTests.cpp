// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITORONLY_DATA

#include "CQTest.h"
#include "Containers/Array.h"
#include "MetasoundArrayRandomNode.h"
#include "MetasoundExecutableOperator.h"
#include "MetasoundFacade.h"
#include "MetasoundFrontendNodeClassRegistry.h"
#include "MetasoundFrontendRegistryKey.h"
#include "MetasoundNodeInterface.h"
#include "MetasoundNodeRegistrationMacro.h"
#include "MetasoundPrimitives.h"
#include "Misc/Paths.h"

namespace Metasound::Test::NodeClassSourceLocationTests
{
	class FOperator : public FNoOpOperator
	{
	public:
		static const FNodeClassMetadata& GetNodeInfo()
		{
			auto Create = []() -> FNodeClassMetadata
			{
				FNodeClassMetadata Metadata
				{
					FNodeClassName{ "Test", "NodeClassSourceLocation", "" },
					1, // Major Version
					0, // Minor Version
					INVTEXT("Node Class Source Location Test"),
					INVTEXT("Test node for the source location recorded by METASOUND_REGISTER_NODE")
				};
				Metadata.AccessFlags = ENodeClassAccessFlags::Hidden;
				return Metadata;
			};
			static const FNodeClassMetadata Info = Create();
			return Info;
		}

		static TUniquePtr<IOperator> CreateOperator(const FBuildOperatorParams& InParams, FBuildResults& OutResults)
		{
			return MakeUnique<FOperator>();
		}
	};

	using FNode = TNodeFacade<FOperator>;

	// Keep the registration on the line after this one.
	constexpr int32 RegistrationLine = __LINE__ + 1;
	METASOUND_REGISTER_NODE(FNode)
}

TEST_CLASS(MetasoundNodeClassSourceLocationTests, "Audio.Metasound.Frontend.NodeClassSourceLocation")
{
	TEST_METHOD(RegisterNodeMacro_RecordsRegisteringFileAndLine)
	{
		using namespace Metasound;
		using namespace Metasound::Frontend;
		using namespace Metasound::Test::NodeClassSourceLocationTests;

		const FNodeClassSourceLocation SourceLocation = INodeClassRegistry::GetChecked().GetSourceLocation(FNodeClassRegistryKey(FOperator::GetNodeInfo()));
		ASSERT_THAT(AreEqual(FPaths::GetCleanFilename(SourceLocation.File), FString(TEXT("MetasoundNodeClassSourceLocationTests.cpp"))));
		ASSERT_THAT(AreEqual(SourceLocation.Line, RegistrationLine));
	}

	TEST_METHOD(ArrayNode_RecordsArrayRegistrationFile)
	{
		using namespace Metasound;
		using namespace Metasound::Frontend;

		const FNodeClassSourceLocation SourceLocation = INodeClassRegistry::GetChecked().GetSourceLocation(FNodeClassRegistryKey(TArrayRandomGetOperator<TArray<float>>::GetNodeInfo()));
		ASSERT_THAT(AreEqual(FPaths::GetCleanFilename(SourceLocation.File), FString(TEXT("MetasoundArrayNodesRegistration.h"))));
		ASSERT_THAT(IsTrue(SourceLocation.Line > 0));
	}

	TEST_METHOD(UnregisteredNode_HasNoSourceLocation)
	{
		using namespace Metasound;
		using namespace Metasound::Frontend;

		const FNodeClassRegistryKey MissingKey(EMetasoundFrontendClassType::External, FMetasoundFrontendClassName{ "Test", "NodeClassSourceLocationMissing", "" }, 1, 0);
		const FNodeClassSourceLocation SourceLocation = INodeClassRegistry::GetChecked().GetSourceLocation(MissingKey);
		ASSERT_THAT(IsTrue(SourceLocation.File.IsEmpty()));
		ASSERT_THAT(AreEqual(SourceLocation.Line, 0));
	}
};

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITORONLY_DATA
