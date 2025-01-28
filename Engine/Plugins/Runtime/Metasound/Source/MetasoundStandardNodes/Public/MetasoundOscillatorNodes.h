// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

#include "MetasoundAudioBuffer.h"
#include "MetasoundBasicNode.h"
#include "MetasoundBuilderInterface.h"
#include "MetasoundDataReferenceCollection.h"
#include "MetasoundExecutableOperator.h"
#include "MetasoundFacade.h"
#include "MetasoundNode.h"
#include "MetasoundOperatorInterface.h"
#include "MetasoundVertex.h"
#include "MetasoundPrimitives.h"

namespace Metasound
{
	class METASOUNDSTANDARDNODES_API FOscilatorNodeBase : public FBasicNode
	{
	protected:
		FOscilatorNodeBase(const FVertexName& InInstanceName, const FGuid& InInstanceID, const FNodeClassMetadata& InInfo, const TSharedRef<IOperatorFactory, ESPMode::ThreadSafe>& InFactory, float InDefaultFrequency, float InDefaultGlideTime, bool bInDefaultEnablement);
		FOscilatorNodeBase(FNodeData InNodeData, TSharedRef<const FNodeClassMetadata> InClassMetadata, TSharedRef<IOperatorFactory> InFactory);

		UE_DEPRECATED(5.6, "This function should not be used")
		float GetDefaultPhaseOffset() const
		{
			return DefaultPhaseOffset; 
		}

		UE_DEPRECATED(5.6, "This function should not be used")
		float GetDefaultFrequency() const
		{
			return DefaultFrequency;
		}

		UE_DEPRECATED(5.6, "This function should not be used")
		float GetDefaultGlideFactor() const
		{
			return DefaultGlideFactor;
		}

		UE_DEPRECATED(5.6, "This function should not be used")
		bool GetDefaultEnablement() const
		{
			return bDefaultEnablement;
		}

		FOperatorFactorySharedRef GetDefaultOperatorFactory() const override
		{
			return Factory;
		}

		TSharedRef<IOperatorFactory, ESPMode::ThreadSafe> Factory;
		FVertexInterface VertexInterface;

	private:
		float DefaultPhaseOffset = 0.f;
		float DefaultFrequency = 440.f;
		float DefaultGlideFactor = 0.0f;
		bool bDefaultEnablement = true;
	};

	class METASOUNDSTANDARDNODES_API FSineOscilatorNode : public FOscilatorNodeBase
	{
	public:
		class FFactory;

		UE_DEPRECATED(5.6, "Do not construct oscillators with this function")
		FSineOscilatorNode(const FVertexName& InInstanceName, const FGuid& InInstanceID, float InDefaultFrequency, float InDefautlGlideTime, bool bInDefaultEnablement);

		FSineOscilatorNode(const FNodeInitData& InInitData);
		FSineOscilatorNode(FNodeData InNodeData, TSharedRef<const FNodeClassMetadata> InMetadata);

		static FNodeClassMetadata CreateNodeClassMetadata();
	};
		
	class METASOUNDSTANDARDNODES_API FSawOscilatorNode : public FOscilatorNodeBase
	{
	public:
		class FFactory;
		UE_DEPRECATED(5.6, "Do not construct oscillators with this function")
		FSawOscilatorNode(const FVertexName& InInstanceName, const FGuid& InInstanceID, float InDefaultFrequency, float InDefautlGlideTime, bool bInDefaultEnablement);

		FSawOscilatorNode(const FNodeInitData& InInitData);
		FSawOscilatorNode(FNodeData InNodeData, TSharedRef<const FNodeClassMetadata> InMetadata);

		static FNodeClassMetadata CreateNodeClassMetadata();
	};

	class METASOUNDSTANDARDNODES_API FTriangleOscilatorNode : public FOscilatorNodeBase
	{
	public:
		class FFactory;
		UE_DEPRECATED(5.6, "Do not construct oscillators with this function")
		FTriangleOscilatorNode(const FVertexName& InInstanceName, const FGuid& InInstanceID, float InDefaultFrequency, float InDefautlGlideTime, bool bInDefaultEnablement);
		FTriangleOscilatorNode(const FNodeInitData& InInitData);
		FTriangleOscilatorNode(FNodeData InNodeData, TSharedRef<const FNodeClassMetadata> InMetadata);

		static FNodeClassMetadata CreateNodeClassMetadata();
	};

	class METASOUNDSTANDARDNODES_API FSquareOscilatorNode : public FOscilatorNodeBase
	{
	public:
		class FFactory;
		UE_DEPRECATED(5.6, "Do not construct oscillators with this function")
		FSquareOscilatorNode(const FVertexName& InInstanceName, const FGuid& InInstanceID, float InDefaultFrequency, float InDefautlGlideTime, bool bInDefaultEnablement);
		FSquareOscilatorNode(const FNodeInitData& InInitData);
		FSquareOscilatorNode(FNodeData InNodeData, TSharedRef<const FNodeClassMetadata> InMetadata);

		static FNodeClassMetadata CreateNodeClassMetadata();
	};

	class METASOUNDSTANDARDNODES_API FLfoNode : public FNodeFacade
	{
	public:		
		FLfoNode(const FNodeInitData& InInitData);
		FLfoNode(FNodeData InNodeData, TSharedRef<const FNodeClassMetadata> InMetadata);
		virtual ~FLfoNode() = default;

		static FNodeClassMetadata CreateNodeClassMetadata();
	};
}
