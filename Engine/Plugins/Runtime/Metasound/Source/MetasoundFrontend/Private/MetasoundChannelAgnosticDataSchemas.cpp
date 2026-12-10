// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MetasoundChannelAgnosticDataSchemas.h"

#include "Algo/AllOf.h"
#include "Algo/AnyOf.h"
#include "Algo/Find.h"
#include "Containers/UnrealString.h"
#include "MetasoundChannelAgnosticType.h"
#include "MetasoundFrontendDataTypeRegistry.h"
#include "MetasoundFrontend/Private/MetasoundJsonBackend.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "StructDeserializer.h"
#include "TypeFamily/ChannelTypeFamily.h"

#define LOCTEXT_NAMESPACE "MetasoundFrontend"

namespace Metasound
{
	static FAutoConsoleCommand DumpDataTypes(TEXT("au.metasound.dump_frontend_datatypes"), TEXT(""), FConsoleCommandDelegate::CreateLambda([]
	{
		using namespace Metasound::Frontend;
		TArray<FName> Names;
		IDataTypeRegistry::Get().GetRegisteredDataTypeNames(Names);
		for (FName i : Names)
		{
			FDataTypeRegistryInfo Info;
			IDataTypeRegistry::Get().GetDataTypeInfo(i, Info);
			UE_LOGF(LogMetaSound, Display, "GetDataTypeInfo: %ls, bIsPolymorphic=%d, bIsAbstract=%d, Base=%ls",
				*i.ToString(), (int32)Info.bIsPolymorphic,(int32)Info.bIsAbstract, *Info.ParentDataTypeName.ToString()  );
		}
	}));

	static FAutoConsoleCommand DumpPolyTypes(TEXT("au.metasound.dump_poly_types"), TEXT(""), FConsoleCommandDelegate::CreateLambda([]
	{
		using namespace Metasound;
	
		TArray<FPolyTypeInfo> All;
		FPolyRegistry::Get().GetAllRegisteredTypes(All);

		for (const FPolyTypeInfo& i : All)
		{
			UE_LOGF(LogMetaSound, Display, "PolyType: %ls, bIsPolymorphic=%d, Base=%ls",
				*i.TypeName.ToString(), (int32)i.bIsPolymorphic, *i.BaseTypeName.ToString());
		}
	}));

	// Brute this for now.
	TOptional<ESpeakerShortNames> LexFromString(const FString& InName)
	{
		for (int32 i = static_cast<int32>(ESpeakerShortNames::DefaultChannel); i < static_cast<int32>(ESpeakerShortNames::NumChannels); i++ )
		{
			const FString SpeakerName = LexToString(static_cast<ESpeakerShortNames>(i));
			if (InName.Equals(SpeakerName, ESearchCase::IgnoreCase))
			{
				return static_cast<ESpeakerShortNames>(i);
			}
		}
		// fail.
		return {};
	}

	static FString MakePrettyString(const TArray<Audio::FDiscreteChannelTypeFamily::FSpeaker>& InSpeakers)
	{
		return FString::JoinBy(InSpeakers,TEXT(", "), [](const Audio::FDiscreteChannelTypeFamily::FSpeaker InSpeaker) -> FString
		{
			return FString::Printf(TEXT("[Name=%s,Az=%2.2f, El=%2.2f]"), *InSpeaker.ID.ToString(), InSpeaker.AzimuthDegrees,
				InSpeaker.ElevationDegrees);
		});
	}

	namespace CatSpeakerListPrivate
	{
		static TMap<FName, FCatSpeakerSchema>& GetSpeakers()
		{
			static TMap<FName, FCatSpeakerSchema> Speakers;
			return Speakers;
		}
	}

	TArray<FName> RegisterCatSpeakers(TConstArrayView<FCatSpeakerSchema> InSpeakers)
	{
		TMap<FName, FCatSpeakerSchema>& Speakers = CatSpeakerListPrivate::GetSpeakers();
		TArray<FName> Added;
		for (const FCatSpeakerSchema& Speaker : InSpeakers)
		{
			if (Speaker.ID.IsNone())
			{
				continue;
			}
			if (const FCatSpeakerSchema* Existing = Speakers.Find(Speaker.ID))
			{
				UE_CLOGF(Added.Contains(Speaker.ID), LogMetaSound, Error, "CAT speaker '%ls' is listed twice; the first entry is kept.", *Speaker.ID.ToString());
				UE_CLOGF(!Added.Contains(Speaker.ID) && Existing->WavChannelBit != Speaker.WavChannelBit, LogMetaSound, Warning,
					"CAT speaker '%ls' is already listed with WAV bit %d; this entry's %d is ignored.", *Speaker.ID.ToString(), Existing->WavChannelBit,
					Speaker.WavChannelBit);
				continue;
			}
			if (Speaker.WavChannelBit != INDEX_NONE && (Speaker.WavChannelBit < 0 || Speaker.WavChannelBit >= EAudioMixerChannel::Unknown))
			{
				UE_LOGF(LogMetaSound, Error, "CAT speaker '%ls' has WavChannelBit %d, outside the WAV channel mask; it is not registered.",
					*Speaker.ID.ToString(), Speaker.WavChannelBit);
				continue;
			}
			if (Speaker.WavChannelBit != INDEX_NONE)
			{
				const int32 Bit = Speaker.WavChannelBit;
				if (const TPair<FName, FCatSpeakerSchema>* Holder = Algo::FindByPredicate(Speakers, [Bit](const TPair<FName, FCatSpeakerSchema>& Pair) { return Pair.Value.WavChannelBit == Bit; }))
				{
					UE_LOGF(LogMetaSound, Error, "CAT speaker '%ls' has WAV bit %d, which '%ls' already holds; it is not registered.",
						*Speaker.ID.ToString(), Bit, *Holder->Key.ToString());
					continue;
				}
			}
			Speakers.Add(Speaker.ID, Speaker);
			Added.Add(Speaker.ID);
		}
		return Added;
	}

	void UnregisterCatSpeakers(TConstArrayView<FName> InSpeakerIds)
	{
		TMap<FName, FCatSpeakerSchema>& Speakers = CatSpeakerListPrivate::GetSpeakers();
		for (const FName Id : InSpeakerIds)
		{
			Speakers.Remove(Id);
		}
	}

	const FCatSpeakerSchema* FindCatSpeaker(const FName InSpeakerId)
	{
		return CatSpeakerListPrivate::GetSpeakers().Find(InSpeakerId);
	}

	// Metasound Discrete, ingests the Schema.
	class FMetasoundDiscreteChannelTypeFamily final : public Audio::FDiscreteChannelTypeFamily
	{
	public:
		using Super = FDiscreteChannelTypeFamily;
		static FSpeaker::ERole ToSpeakerRole(const ECatSpeakerRole InRole)
		{
			// No default, so a new role fails to compile here rather than loading as Main and panning.
			switch (InRole)
			{
				case ECatSpeakerRole::Main:	return FSpeaker::ERole::Main;
				case ECatSpeakerRole::LFE:	return FSpeaker::ERole::LFE;
			}
			checkNoEntry();
			return FSpeaker::ERole::Main;
		}

		static TArray<FSpeaker> MakeOrderFromSchema(const FCatDiscreteDataSchema& InSchema)
		{
			// RegisterCatSchemas has checked every ID against the speaker list and filled in directions. The authored
			// order is the channel order.
			TArray<FSpeaker> Speakers;
			for (const FCatDiscreteChannel& i : InSchema.Speakers)
			{
				const FCatSpeakerSchema* Listed = FindCatSpeaker(i.ID);
				check(Listed);
				Speakers.Emplace(
					FSpeaker
					{
						.ID = i.ID,
						.AzimuthDegrees = i.AzimuthDegrees,
						.ElevationDegrees = i.ElevationDegrees,
						.bIsSpatialized = Listed->bIsSpatialized,
						.Role = ToSpeakerRole(Listed->Role),
						.bIsReserved = i.bIsReserved,
#if WITH_EDITORONLY_DATA
						.DisplayName = Listed->DisplayName,
#endif // WITH_EDITORONLY_DATA
						.WavChannelBit = (Listed->WavChannelBit != INDEX_NONE) ? TOptional<uint8>(static_cast<uint8>(Listed->WavChannelBit)) : TOptional<uint8>(),
					});
			}

			// A speaker without a WAV bit (a wide, say) just means no mask. Every bit there but out of WAV order is
			// more likely an authoring slip, since the format then has no mask either.
			const bool bAllHaveWavBits = !Speakers.IsEmpty() && Algo::AllOf(Speakers, [](const FSpeaker& i) { return i.WavChannelBit.IsSet(); });
			bool bWavBitsAscend = true;
			for (int32 Index = 1; bAllHaveWavBits && Index < Speakers.Num(); ++Index)
			{
				bWavBitsAscend &= *Speakers[Index - 1].WavChannelBit < *Speakers[Index].WavChannelBit;
			}
			UE_CLOGF(bAllHaveWavBits && !bWavBitsAscend, LogMetaSound, Warning, "CAT format '%ls' lists its speakers out of WAV channel order, so it has no channel mask: %ls",
				*InSchema.Name.ToString(), *MakePrettyString(Speakers));
			return Speakers;
		}

		FMetasoundDiscreteChannelTypeFamily(const FCatDiscreteDataSchema& InSchema, Audio::IChannelTypeRegistry& InRegistry, bool bInIsParentsDefault)
			: Super(InSchema.Name, InRegistry.FindChannel(InSchema.BaseType), InSchema.FriendlyName, MakeOrderFromSchema(InSchema), bInIsParentsDefault, InSchema.bIsAbstract)
		{
#if WITH_EDITORONLY_DATA
			SetHiddenInEditor(InSchema.bHiddenInEditor);
#endif // WITH_EDITORONLY_DATA
			UE_LOGF(LogMetaSound, Verbose, "Discrete: Unique=%ls\tNumChannels=%d\tParent=%ls\tFriendlyName=%ls\tDefault=%ls\tOrder=[%ls]\tAbstract=%ls",
				*InSchema.Name.ToString(),
				Order.Num(),
				*InSchema.BaseType.ToString(),
				*InSchema.FriendlyName.ToString(),
				ToCStr(LexToString(bInIsParentsDefault)),
				*MakePrettyString(Order),
				ToCStr(LexToString(InSchema.bIsAbstract)));
		}
	};

	class FMetasoundSoundfieldChannelTypeFamily final : public Audio::FSoundfieldChannelTypeFamily
	{
	public:
		using Super = FSoundfieldChannelTypeFamily;
		
		FMetasoundSoundfieldChannelTypeFamily(const FCatSoundfieldDataSchema& InSchema, Audio::IChannelTypeRegistry& InRegistry, bool bInIsParentsDefault)
			: Super(InSchema.Name,  InSchema.NumOrders, InRegistry.FindChannel(InSchema.BaseType), InSchema.FriendlyName, bInIsParentsDefault, InSchema.bIsAbstract)
		{
#if WITH_EDITORONLY_DATA
			SetHiddenInEditor(InSchema.bHiddenInEditor);
#endif // WITH_EDITORONLY_DATA
			UE_LOGF(LogMetaSound, Verbose, "Soundfield: Unique=%ls\tParent=%ls\tFriendlyName=%ls\tOrder=%d\tDefault=%ls\tAbstract=%ls",
				*InSchema.Name.ToString(),
				*InSchema.BaseType.ToString(),
				*InSchema.FriendlyName.ToString(),
				GetAmbisonicsOrder(),
				ToCStr(LexToString(bInIsParentsDefault)),
				ToCStr(LexToString(InSchema.bIsAbstract)));
		}
	};

	class FMetasoundCompositeChannelTypeFamily final : public Audio::FCompositeChannelTypeFamily
	{
	public:
		using Super = FCompositeChannelTypeFamily;

		FMetasoundCompositeChannelTypeFamily(const FCatCompositeDataSchema& InSchema, Audio::IChannelTypeRegistry& InRegistry, bool bInIsParentsDefault)
			: Super(InSchema.Name,InRegistry.FindChannel(InSchema.BaseType), InSchema.FriendlyName, bInIsParentsDefault, InSchema.bIsAbstract)
		{
#if WITH_EDITORONLY_DATA
			SetHiddenInEditor(InSchema.bHiddenInEditor);
#endif // WITH_EDITORONLY_DATA
			UE_LOGF(LogMetaSound, Verbose, "Composite: Unique=%ls\tParent=%ls\tFriendlyName=%ls\tDefault=%ls\tAbstract=%ls",
				*InSchema.Name.ToString(),
				*InSchema.BaseType.ToString(),
				*InSchema.FriendlyName.ToString(),
				ToCStr(LexToString(bInIsParentsDefault)),
				ToCStr(LexToString(InSchema.bIsAbstract)));
		}	
	};

	template <typename DataType, EVertexAccessType VertexAccess = EVertexAccessType::Reference>
	class TPolyInputNodeOperatorFactory : public IOperatorFactory
	{
		static constexpr bool bIsReferenceVertexAccess = VertexAccess == EVertexAccessType::Reference;
		static constexpr bool bIsValueVertexAccess = VertexAccess == EVertexAccessType::Value;

		static_assert(bIsValueVertexAccess || bIsReferenceVertexAccess, "Unsupported EVertexAccessType");

		// Choose which data reference type is created based on template parameters
		using FPassThroughDataReference = std::conditional_t<bIsReferenceVertexAccess, TDataReadReference<DataType>, TDataValueReference<DataType>>;

		// Return correct data reference type based on vertex access type for pass through scenario.
		FPassThroughDataReference CreatePassThroughDataReference(const FAnyDataReference& InRef)
		{
			if constexpr (bIsReferenceVertexAccess)
			{
				return InRef.GetDataReadReference<DataType>();
			}
			else if constexpr (bIsValueVertexAccess)
			{
				return InRef.GetDataValueReference<DataType>();
			}
			else
			{
				static_assert("Unsupported EVertexAccessType");
			}
		}

	public:
		explicit TPolyInputNodeOperatorFactory(const FVertexName& InVertexName)
			: VertexName(InVertexName)
		{
		}

		virtual TUniquePtr<IOperator> CreateOperator(const FBuildOperatorParams& InParams, FBuildResults& OutResults) override
		{
			using namespace MetasoundInputNodePrivate;

			if (const FAnyDataReference* Ref = InParams.InputData.FindDataReference(VertexName))
			{
				if constexpr (bIsReferenceVertexAccess)
				{
					if (EDataReferenceAccessType::Write == Ref->GetAccessType())
					{
						return MakeUnique<TNonOwningInputOperator<DataType, VertexAccess>>(VertexName, Ref->GetDataWriteReference<DataType>());
					}
				}
				// Pass through input value
				return MakeUnique<TPassThroughOperator<DataType, VertexAccess>>(VertexName, CreatePassThroughDataReference(*Ref));
			}
			else
			{
				// Owned input value
				return MakeUnique<TInputOperator<DataType, VertexAccess>>(VertexName, InParams.OperatorSettings, InParams.InputData);
			}
		}

	private:
		FVertexName VertexName;
	};

	// Polymorphic Specific INPUT NODE.
	template<typename DataType, EVertexAccessType VertexAccess=EVertexAccessType::Reference>
	class TPolyInputNode : public FInputNode
	{
		static constexpr bool bIsConstructorInput = VertexAccess == EVertexAccessType::Value;
		static constexpr bool bIsSupportedConstructorInput = TIsConstructorVertexSupported<DataType>::Value && bIsConstructorInput;
		static constexpr bool bIsReferenceInput = VertexAccess == EVertexAccessType::Reference;
		static constexpr bool bIsSupportedReferenceInput = TLiteralTraits<DataType>::bIsParsableFromAnyLiteralType && bIsReferenceInput;

		static constexpr bool bIsSupportedInput = bIsSupportedConstructorInput || bIsSupportedReferenceInput;

	public:
		// If true, this node can be instantiated by the Frontend.
		static constexpr bool bCanRegister = bIsSupportedInput;
		
		static FNodeClassMetadata CreateNodeClassMetadata(const FVertexName& InVertexName, const FName InConcreteTypeName)
		{
			return FInputNode::CreateNodeClassMetadata(InVertexName, InConcreteTypeName, VertexAccess);
		}


		explicit TPolyInputNode(FInputNodeConstructorParams&& InParams)
		:	FInputNode(MoveTemp(InParams), InParams.PolymorphicTypeName, VertexAccess, MakeShared<TPolyInputNodeOperatorFactory<DataType, VertexAccess>>(InParams.VertexName))
		{
		}

		explicit TPolyInputNode(const FVertexName& InVertexName, FNodeData InNodeData, TSharedRef<const FNodeClassMetadata> InClassMetadata)
		: FInputNode(MakeShared<TPolyInputNodeOperatorFactory<DataType, VertexAccess>>(InVertexName), MoveTemp(InNodeData), MoveTemp(InClassMetadata))
		{
		}
	};

	// Matches old behavor. Anything not containing class metadata will use a default constructed class.
	// Distinct name from the MetasoundDataTypeRegistrationMacro.cpp helper: in a unity blob ADL makes an unqualified call ambiguous.
	static FMetasoundFrontendClass GenerateCatClassOrEmpty(const TSharedPtr<const Metasound::FNodeClassMetadata>& InClassMetadata, EMetasoundFrontendClassType InClassType)
	{
		if (InClassMetadata.IsValid())
		{
			return Metasound::Frontend::GenerateClass(*InClassMetadata, InClassType);
		}

		return FMetasoundFrontendClass();
	}

	template<typename SchemaType, typename CppChannelType, typename CppDataType>
	void AddCatDataFormat(const SchemaType& InSchema, bool bInIsParentsDefault)
	{
		using namespace Metasound;
		using namespace Metasound::Frontend;

		using FBaseType = CppDataType;

		struct FDataDrivenEntry : IDataTypeRegistryEntry 
		{
			static FDataTypeRegistryInfo MakeInfo(const SchemaType& InSchema)
			{
				FDataTypeRegistryInfo Info;

				Info.DataTypeName =  InSchema.Name; 

				// The preferred constructor argument type for creating instances of the data type.
				Info.PreferredLiteralType = ELiteralType::String;

				// Constructor argument support in TDataTypeLiteralFactory<TDataType>;
				Info.bIsParsable = true;
				Info.bIsDefaultParsable = false;
				Info.bIsBoolParsable = false;
				Info.bIsIntParsable = false;
				Info.bIsFloatParsable = false;
				Info.bIsStringParsable = true;
				Info.bIsProxyParsable = false;
				Info.bIsUniquePtrProxyParsable_DEPRECATED = false;
				Info.bIsDefaultArrayParsable = false;
				Info.bIsBoolArrayParsable = false;
				Info.bIsIntArrayParsable = false;
				Info.bIsFloatArrayParsable = false;
				Info.bIsStringArrayParsable = false;
				Info.bIsProxyArrayParsable = false;
				Info.bIsUniquePtrProxyArrayParsable_DEPRECATED = false;

				// Is a TEnum wrapped enum
				Info.bIsEnum = false;

				// Whether exact types are required
				Info.bIsExplicit = false;

				// Determines whether the type can be used with send/receive transmitters
				Info.bIsTransmittable = false;

				// Returns if DataType is a Variable type
				Info.bIsVariable = false;

				// Returns if DataType can be used for constructor vertices.
				Info.bIsConstructorType = false;

				// Returns if DataType represents an array type (ex. TArray<float>, TArray<int32>, etc.).
				Info.bIsArrayType = false;

				// Returns if DataType supports array parsing and passing array of base type to constructor.
				Info.bIsArrayParseable = false;

				// If provided in registration call, UClass this datatype was registered with.
				Info.ProxyGeneratorClass = nullptr;
			
				// If this type is polymorphic.
				Info.bIsPolymorphic = true;
				Info.bIsAbstract = InSchema.bIsAbstract;

				// If this type is polymorphic, what is its parent.
				Info.ParentDataTypeName = InSchema.BaseType;
				Info.DefaultConcreteDataTypeName = InSchema.DefaultConcreteType;
			
				return Info;
			}

			void InitNodeClasses()
			{
				const FName DataTypeName = Info.DataTypeName; 
				const FName UnnamedVertex;

				if (Info.bIsParsable)
				{
					const FNodeClassMetadata InputMeta  = FInputNode::CreateNodeClassMetadata(UnnamedVertex, DataTypeName, EVertexAccessType::Reference);
					const FNodeClassMetadata OutputMeta = FOutputNode::CreateNodeClassMetadata(UnnamedVertex, DataTypeName, EVertexAccessType::Reference);
					const FNodeClassMetadata LiteralMeta = FLiteralNode::GetNodeMetadata(DataTypeName, EVertexAccessType::Reference);

					using namespace Metasound::VariableNames;

					// Variable.
					FNodeClassMetadata VarMeta = TVariableNode<FBaseType>::CreateNodeClassMetadata();                      
					VarMeta.ClassName = GetVariableNodeClassName(DataTypeName);                                           

					// Mutator.
					FNodeClassMetadata MutMeta = MetasoundVariableNodesPrivate::TVariableMutatorOperator<FBaseType>::GetNodeInfo();
					MutMeta.ClassName = GetVariableMutatorNodeClassName(DataTypeName);                                   

					// Variable accessor
					FNodeClassMetadata AccMeta = MetasoundVariableNodesPrivate::TVariableAccessorOperator<FBaseType>::GetNodeInfo();
					AccMeta.ClassName = GetVariableAccessorNodeClassName(DataTypeName);                                 

					// Deffered.
					FNodeClassMetadata DefMeta = MetasoundVariableNodesPrivate::TVariableDeferredAccessorOperator<FBaseType>::GetNodeInfo();
					DefMeta.ClassName = GetVariableDeferredAccessorNodeClassName(DataTypeName);
					InitNodeClassesBase(InputMeta, OutputMeta, LiteralMeta, VarMeta, MutMeta, AccMeta, DefMeta);
				}

				if (Info.bIsConstructorType)
				{
					InitNodeClassesBaseConstructor(
						FInputNode::CreateNodeClassMetadata(UnnamedVertex, DataTypeName, EVertexAccessType::Value),	
						FOutputNode::CreateNodeClassMetadata(UnnamedVertex, DataTypeName, EVertexAccessType::Value)
					);
				}
			}

			void InitRawAssignmentFunction()
			{
				if constexpr (TIsCopyable<CppDataType>::Value)
				{
					this->RawAssignmentFunction = [](const void* Src, void* Dest)
						{
							*(static_cast<FBaseType*>(Dest)) = *(static_cast<const FBaseType*>(Src));
						};
				}
			}

			void InitLiteralAssignmentFunction()
			{
				if constexpr (TIsCopyable<CppDataType>::Value)
				{
					if (Info.bIsParsable)
					{
						this->LiteralAssignmentFunction = [](const FOperatorSettings& InOperatorSettings, const FLiteral& InLiteral, const FAnyDataReference& OutDataRef)
							{
								*OutDataRef.GetWritableValue<FBaseType>() = TDataTypeLiteralFactory<FBaseType>::CreateExplicitArgs(InOperatorSettings, InLiteral);
							};
					}
				}
			}

			void InitPolymorphicInterface(const SchemaType& InSchema)
			{
				this->PolymorphicInterface = MakeShared<FPolymorphicDataTypeBase>(InSchema.Name, InSchema.BaseType);
			}
	

			FDataDrivenEntry(const SchemaType& InSchema)
				: Info(MakeInfo(InSchema))
			{
				InitNodeClasses();
				InitRawAssignmentFunction();
				InitLiteralAssignmentFunction();
				InitPolymorphicInterface(InSchema);
			}

			virtual ~FDataDrivenEntry() override = default;
		
			UE_DEPRECATED_OVERRIDE(5.6, "Cloning is not required for IDataTypeRegistryEntries")
			virtual TUniquePtr<IDataTypeRegistryEntry> Clone() const override
			{
				// The outer reference is cloned, this type is non-copyable.
				checkNoEntry();
				return {};
			}
		
			virtual const FDataTypeRegistryInfo& GetDataTypeInfo() const override
			{
				return Info;
			}
			virtual TSharedPtr<const IEnumDataTypeInterface> GetEnumInterface() const override
			{
				return {}; 
			}
			virtual TSharedPtr<IPolymorphicDataTypeInterface> GetPolymorphicInterface() const override
			{
				return PolymorphicInterface;;
			}

			virtual FMetasoundFrontendClass GetFrontendInputClass() const override
			{
				return GenerateCatClassOrEmpty(InputClassMetadata, EMetasoundFrontendClassType::Input);
			}

			virtual TSharedPtr<const Metasound::FNodeClassMetadata> GetInputClassMetadata() const override
			{
				return InputClassMetadata;
			}

			virtual FMetasoundFrontendClass GetFrontendConstructorInputClass() const override
			{
				return GenerateCatClassOrEmpty(ConstructorInputClassMetadata, EMetasoundFrontendClassType::Input);
			}

			virtual TSharedPtr<const Metasound::FNodeClassMetadata> GetConstructorInputClassMetadata() const override
			{
				return ConstructorInputClassMetadata;
			}

			virtual const FMetasoundFrontendClass& GetFrontendLiteralClass() const override
			{
				return LiteralClass;
			}

			virtual FMetasoundFrontendClass GetFrontendOutputClass() const override
			{
				return GenerateCatClassOrEmpty(OutputClassMetadata, EMetasoundFrontendClassType::Output);
			}

			virtual TSharedPtr<const FNodeClassMetadata> GetOutputClassMetadata() const override
			{
				return OutputClassMetadata;
			}

			virtual FMetasoundFrontendClass GetFrontendConstructorOutputClass() const override
			{
				return GenerateCatClassOrEmpty(ConstructorOutputClassMetadata, EMetasoundFrontendClassType::Output);
			}

			virtual TSharedPtr<const FNodeClassMetadata> GetConstructorOutputClassMetadata() const override
			{
				return ConstructorOutputClassMetadata;
			}

			virtual FMetasoundFrontendClass GetFrontendVariableClass() const override
			{
				return GenerateCatClassOrEmpty(VariableClassMetadata, EMetasoundFrontendClassType::Variable);
			}

			virtual TSharedPtr<const FNodeClassMetadata> GetVariableClassMetadata() const override
			{
				return VariableClassMetadata;
			}

			virtual FMetasoundFrontendClass GetFrontendVariableMutatorClass() const override
			{
				return GenerateCatClassOrEmpty(VariableMutatorClassMetadata, EMetasoundFrontendClassType::VariableMutator);
			}

			virtual TSharedPtr<const FNodeClassMetadata> GetVariableMutatorClassMetadata() const override
			{
				return VariableMutatorClassMetadata;
			}

			virtual FMetasoundFrontendClass GetFrontendVariableAccessorClass() const override
			{
				return GenerateCatClassOrEmpty(VariableAccessorClassMetadata, EMetasoundFrontendClassType::VariableAccessor);
			}

			virtual TSharedPtr<const FNodeClassMetadata> GetVariableAccessorClassMetadata() const override
			{
				return VariableAccessorClassMetadata;
			}

			virtual FMetasoundFrontendClass GetFrontendVariableDeferredAccessorClass() const override
			{
				return GenerateCatClassOrEmpty(VariableDeferredAccessorClassMetadata, EMetasoundFrontendClassType::VariableDeferredAccessor);
			}

			virtual TSharedPtr<const FNodeClassMetadata> GetVariableDeferredAccessorClassMetadata() const override
			{
				return VariableDeferredAccessorClassMetadata;
			}

			virtual const IParameterAssignmentFunction& GetRawAssignmentFunction() const override
			{
				return RawAssignmentFunction;
			}

			virtual FLiteralAssignmentFunction GetLiteralAssignmentFunction() const override
			{
				return LiteralAssignmentFunction;
			}

			virtual TUniquePtr<INode> CreateOutputNode(FNodeData InNodeData) const override
			{
				if (OutputClassMetadata)
				{
					const FOutputVertexInterface& Outputs = InNodeData.Interface.GetOutputInterface();
					if (ensure(Outputs.Num() == 1))
					{
						const FVertexName& VertexName = Outputs.At(0).VertexName;
						return MakeUnique<FOutputNode>(VertexName, MoveTemp(InNodeData), OutputClassMetadata.ToSharedRef());
					}
				}

				return TUniquePtr<INode>(nullptr);
			}

			virtual TUniquePtr<INode> CreateConstructorOutputNode(FNodeData InNodeData) const override
			{
				if (ConstructorOutputClassMetadata)
				{
					const FOutputVertexInterface& Outputs = InNodeData.Interface.GetOutputInterface();
					if (ensure(Outputs.Num() == 1))
					{
						const FVertexName& VertexName = Outputs.At(0).VertexName;
						return MakeUnique<FOutputNode>(VertexName, MoveTemp(InNodeData), ConstructorOutputClassMetadata.ToSharedRef());
					}
				}
				return TUniquePtr<INode>(nullptr);
			}

			FORCENOINLINE void InitNodeClassesBase(
				const FNodeClassMetadata& InInputClassMetadata,
				const FNodeClassMetadata& InOutputClassMetadata,
				const FNodeClassMetadata& InLiteralPrototypeMetadata,
				const FNodeClassMetadata& InVariableClassMetadata,
				const FNodeClassMetadata& InVariableMutatorClassMetadata,
				const FNodeClassMetadata& InVariableAccessorClassMetadata,
				const FNodeClassMetadata& InVariableDeferredAccessorClassMetadata
			)
			{
				this->InputClassMetadata = MakeShared<FNodeClassMetadata>(InInputClassMetadata);
				this->OutputClassMetadata = MakeShared<Metasound::FNodeClassMetadata>(InOutputClassMetadata);

				this->LiteralClass = GenerateClass(InLiteralPrototypeMetadata, EMetasoundFrontendClassType::Literal);

				this->VariableClassMetadata = MakeShared<FNodeClassMetadata>(InVariableClassMetadata);
				this->VariableMutatorClassMetadata = MakeShared<FNodeClassMetadata>(InVariableMutatorClassMetadata);
				this->VariableAccessorClassMetadata = MakeShared<FNodeClassMetadata>(InVariableAccessorClassMetadata);
				this->VariableDeferredAccessorClassMetadata = MakeShared<FNodeClassMetadata>(InVariableDeferredAccessorClassMetadata);
			}

			FORCENOINLINE void InitNodeClassesBaseConstructor(
				const FNodeClassMetadata& InConstructorInputClassMetadata,
				const FNodeClassMetadata& InConstructorOutputClassMetadata
			)
			{
				this->ConstructorInputClassMetadata = MakeShared<Metasound::FNodeClassMetadata>(InConstructorInputClassMetadata);
				this->ConstructorOutputClassMetadata = MakeShared<Metasound::FNodeClassMetadata>(InConstructorOutputClassMetadata);
			}


			virtual TUniquePtr<INode> CreateInputNode(Metasound::FNodeData InNodeData) const override
			{
				if (InputClassMetadata)
				{
					const FInputVertexInterface& Inputs = InNodeData.Interface.GetInputInterface();
					if (ensure(Inputs.Num() == 1))
					{
						const FVertexName& VertexName = Inputs.At(0).VertexName;
						return MakeUnique<TPolyInputNode<FBaseType, EVertexAccessType::Reference>>(VertexName, MoveTemp(InNodeData), InputClassMetadata.ToSharedRef());
					}
				}
				return TUniquePtr<INode>(nullptr);
			}

			using TDataType = FBaseType;

			virtual TUniquePtr<INode> CreateConstructorInputNode(FNodeData InNodeData) const override
			{
				if (Info.bIsParsable && Info.bIsConstructorType)
				{
					if (ConstructorInputClassMetadata)
					{
						const FInputVertexInterface& Inputs = InNodeData.Interface.GetInputInterface();
						if (ensure(Inputs.Num() == 1))
						{
							const FVertexName& VertexName = Inputs.At(0).VertexName;
							return MakeUnique<TPolyInputNode<TDataType, EVertexAccessType::Value>>(
								VertexName, MoveTemp(InNodeData), ConstructorInputClassMetadata.ToSharedRef());
						}
					}
				}
				return TUniquePtr<INode>(nullptr);
			}

			virtual TUniquePtr<INode> CreateVariableNode(FLiteral InLiteral, FNodeData InNodeData) const override
			{
				if (Info.bIsParsable)
				{
					if (VariableClassMetadata)
					{
						return MakeUnique<TVariableNode<TDataType>>(MoveTemp(InLiteral), MoveTemp(InNodeData), VariableClassMetadata.ToSharedRef());
					}
				}
				return TUniquePtr<INode>(nullptr);
			}

			virtual TUniquePtr<INode> CreateVariableMutatorNode(FNodeData InNodeData) const override
			{
				if (Info.bIsParsable)
				{
					if (VariableMutatorClassMetadata)
					{
						return MakeUnique<TVariableMutatorNode<TDataType>>(MoveTemp(InNodeData), VariableMutatorClassMetadata.ToSharedRef());
					}
				}
				return TUniquePtr<INode>(nullptr);
			}

			virtual TUniquePtr<INode> CreateVariableAccessorNode(FNodeData InNodeData) const override
			{
				if (Info.bIsParsable)
				{
					if (VariableAccessorClassMetadata)
					{
						return MakeUnique<TVariableAccessorNode<TDataType>>(MoveTemp(InNodeData), VariableAccessorClassMetadata.ToSharedRef());
					}
				}
				return TUniquePtr<INode>(nullptr);
			}

			virtual TUniquePtr<INode> CreateVariableDeferredAccessorNode(FNodeData InNodeData) const override
			{
				if (Info.bIsParsable)
				{
					if (VariableDeferredAccessorClassMetadata)
					{
						return MakeUnique<TVariableDeferredAccessorNode<TDataType>>(MoveTemp(InNodeData), VariableDeferredAccessorClassMetadata.ToSharedRef());
					}
				}
				return TUniquePtr<INode>(nullptr);
			}

			virtual TOptional<FAnyDataReference> CreateDataReference(EDataReferenceAccessType InAccessType, const FLiteral& InLiteral,
																	 const FOperatorSettings& InOperatorSettings) const override
			{
				using enum EDataReferenceAccessType;;
				switch (InAccessType)
				{
				case Read: return  FAnyDataReference(TDataReadReference<CppDataType>::CreateNew(InOperatorSettings, Info.DataTypeName));
				case Write: return FAnyDataReference(TDataWriteReference<CppDataType>::CreateNew(InOperatorSettings, Info.DataTypeName));
				case Value: return FAnyDataReference(TDataValueReference<CppDataType>::CreateNew(InOperatorSettings, Info.DataTypeName));
				default:
					checkNoEntry();
				}
				return {};
			}


			virtual TSharedPtr<Audio::IProxyData> CreateProxy(UObject* InObject) const override { return {}; }
			virtual TSharedPtr<IDataChannel, ESPMode::ThreadSafe> CreateDataChannel(const Metasound::FOperatorSettings&) const override { return {}; }

			// Stubbed deprecated methods still required by interface
			virtual TUniquePtr<INode> CreateLiteralNode(Metasound::FLiteralNodeConstructorParams&&) const override { return {}; }
			virtual TUniquePtr<INode> CreateReceiveNode(const Metasound::FNodeInitData&) const override { return {}; }

			FDataTypeRegistryInfo Info;
			TSharedPtr<const FNodeClassMetadata> InputClassMetadata;
			TSharedPtr<const FNodeClassMetadata> ConstructorInputClassMetadata;
			TSharedPtr<const FNodeClassMetadata> OutputClassMetadata;
			TSharedPtr<const FNodeClassMetadata> ConstructorOutputClassMetadata;

			// The only descriptor still retained. See IDataTypeRegistryEntry::GetFrontendLiteralClass.
			FMetasoundFrontendClass LiteralClass;

			TSharedPtr<const FNodeClassMetadata> VariableClassMetadata;
			TSharedPtr<const FNodeClassMetadata> VariableMutatorClassMetadata;
			TSharedPtr<const FNodeClassMetadata> VariableAccessorClassMetadata;
			TSharedPtr<const FNodeClassMetadata> VariableDeferredAccessorClassMetadata;
			TSharedPtr<IEnumDataTypeInterface> EnumInterface;
			TSharedPtr<IPolymorphicDataTypeInterface> PolymorphicInterface;
			IParameterAssignmentFunction RawAssignmentFunction;
			FLiteralAssignmentFunction LiteralAssignmentFunction = nullptr;
		};

		ensure(Audio::GetChannelRegistry().RegisterType(InSchema.Name, MakeUnique<CppChannelType>(InSchema, Audio::GetChannelRegistry(), bInIsParentsDefault)));		
		{
			// FDataDrivenEntry's node class metadata is allocated evaluating the argument, so the
			// scope inside RegisterDataType is entered too late to see it. The channel registry
			// above is a different subsystem and stays out.
			LLM_SCOPE_BYTAG(Audio_MetaSound_Registry_DataType);
			ensure(IDataTypeRegistry::Get().RegisterDataType(MakeUnique<FDataDrivenEntry>(InSchema)));
		}
	}

	template<typename SchemaType>
	bool BuildSchemaLoadOrder(const TMap<FName, SchemaType>& InSchemas, 
		TArray<FName>& OutLoadOrder, FName& OutProblemNode, FName& OutProblemParent, TArray<FName>& OutCyclicNodes)
	{
		OutLoadOrder.Reset();
		OutCyclicNodes.Reset();
		OutProblemNode = {};
		OutProblemParent = {};
		
		TMap<FName, TArray<FName>> ChildrenMap;
		TMap<FName, int32> Degree;
		ChildrenMap.Reserve(InSchemas.Num());
		Degree.Reserve(InSchemas.Num());
		
		for (auto i : InSchemas)
		{
			Degree.Add(i.Key, 0);
			ChildrenMap.FindOrAdd(i.Key);
		}
		for (auto i : InSchemas)
		{
			const FName Child = i.Key;
			const FName Parent = i.Value.BaseType;

			// No parent?
			if (Parent.IsNone())
			{
				continue;
			}
			// In Loading Q?
			else if (InSchemas.Contains(Parent))
			{
				ChildrenMap.FindOrAdd(Parent).Add(Child);
				++Degree.FindChecked(Child);
			}
			// Already registered as a type?
			else if (!Audio::GetChannelRegistry().FindChannel(Parent))
			{
				OutProblemNode = Child;
				OutProblemParent = Parent;
				return false;  // fail.
			}
		}

		TArray<FName> Ready;
		Ready.Reserve(InSchemas.Num());
		for (auto i : Degree)
		{
			// Add everything with 
			if (i.Value == 0)
			{
				Ready.Add(i.Key);
			}
		}

		while (Ready.Num() > 0)
		{
			const FName Current = Ready.Pop();
			OutLoadOrder.Add(Current);
			if (const TArray<FName>* Children  = ChildrenMap.Find(Current))
			{
				for (const FName Child : *Children)
				{
					if (int32& Deg = Degree.FindChecked(Child); !--Deg)
					{
						Ready.Add(Child);
					}
				}
			}
		}

		if (OutLoadOrder.Num() != InSchemas.Num())
		{
			for (auto i : Degree)
			{
				if (i.Value > 0)
				{
					OutCyclicNodes.Add(i.Key);
				}
			}
			
			// Cyclic, fail.
			return false;
		}
		
		// Success.
		return true;
	}
	
	// Deserializes the loose JSON CAT schemas of one family into structs -- no namespacing, topo-sort,
	// or registration (that's RegisterCatSchemas' job). Legacy data source, kept for the migration
	// importer / offline reimport; the production source is the cooked UDataAsset via the provider.
	template<typename SchemaType, typename CppChannelType>
	TArray<SchemaType> DeserializeSchemasFromJson(const FString& Path)
	{
		TArray<SchemaType> OutSchemas;

		TArray<FString> SchemasFiles;
		IFileManager::Get().FindFiles(SchemasFiles, *Path, TEXT(".json"));

		OutSchemas.Reserve(SchemasFiles.Num());
		for (int32 i = 0; i < SchemasFiles.Num(); i++)
		{
			const FString File = Path / SchemasFiles[i];
			if (TUniquePtr<FArchive> Reader = TUniquePtr<FArchive>(IFileManager::Get().CreateFileReader(*File)))
			{
				TJsonStructDeserializerBackend<DefaultCharType> Backend(*Reader);
				SchemaType Schema;
				FStructDeserializer::Deserialize(Schema, Backend);
				if (ensureMsgf(Schema.FamilyType == CppChannelType::GetFamilyTypeName(),
					TEXT("Failed load schema. File=%s, LastError=%s"), *File, *Backend.GetLastErrorMessage()))
				{
					OutSchemas.Add(MoveTemp(Schema));
				}
			}
		}

		return OutSchemas;
	}

	// A vertex set to an abstract data type takes its default concrete data type. The channel registry records a default as the parent's
	// direct child, so each default must be a direct child in the family. An invalid default is cleared, so the abstract data type resolves
	// to no concrete data type rather than an unrelated one. The family's C++ data type names its default the same way.
	// A default found in neither this batch nor the registry is kept, because a later batch can register it.
	template<typename SchemaType>
	void ClearInvalidDefaultConcreteTypes(TMap<FName, SchemaType>& InOutSchemas, FName InFamilyDataTypeName, FName InFamilyDefault)
	{
		// An empty family is the missing-schema fallback, which has no defaults to check.
		if (InOutSchemas.IsEmpty())
		{
			return;
		}

		auto CanBeDefault = [&InOutSchemas](FName InDataType, FName InParent)
		{
			if (InDataType.IsNone())
			{
				return false;
			}
			if (const SchemaType* Schema = InOutSchemas.Find(InDataType))
			{
				return Schema->BaseType == InParent;
			}
			// IsRegistered first: GetDataTypeInfo logs an error for a type that simply isn't registered yet.
			const Metasound::Frontend::IDataTypeRegistry& Registry = Metasound::Frontend::IDataTypeRegistry::Get();
			Metasound::Frontend::FDataTypeRegistryInfo Info;
			if (Registry.IsRegistered(InDataType) && Registry.GetDataTypeInfo(InDataType, Info))
			{
				return Info.ParentDataTypeName == InParent;
			}
			return true;
		};

		UE_CLOGF(!CanBeDefault(InFamilyDefault, InFamilyDataTypeName), LogMetaSound, Error,
			"CAT data type '%ls' is abstract and its default concrete data type '%ls' is not a schema directly below it.",
			*InFamilyDataTypeName.ToString(), *InFamilyDefault.ToString());

		for (TPair<FName, SchemaType>& Pair : InOutSchemas)
		{
			SchemaType& Schema = Pair.Value;
			if (Schema.bIsAbstract && !CanBeDefault(Schema.DefaultConcreteType, Pair.Key))
			{
				UE_LOGF(LogMetaSound, Error, "CAT data type '%ls' is abstract and its DefaultConcreteType '%ls' is not a schema directly below it.",
					*Pair.Key.ToString(), *Schema.DefaultConcreteType.ToString());
				Schema.DefaultConcreteType = NAME_None;
			}
		}
	}

	// Registers one CAT family: applies the "Cat:" namespace, orders parents before children, and
	// registers each type -- skipping names already present so multi-source registration never
	// double-registers (which would trip the DefaultChild / bitmask asserts). Returns what it registered.
	template<typename SchemaType, typename CppChannelType, typename CppDataType>
	TArray<FName> RegisterCatSchemaFamily(TConstArrayView<SchemaType> InSchemas)
	{
		TMap<FName, SchemaType> Schemas;
		Schemas.Reserve(InSchemas.Num());
		for (const SchemaType& InSchema : InSchemas)
		{
			SchemaType Schema = InSchema;
			Schema.Name = AddCatNamespaceToName(Schema.Name);
			Schema.BaseType = AddCatNamespaceToName(Schema.BaseType);
			if (!Schema.DefaultConcreteType.IsNone())
			{
				Schema.DefaultConcreteType = AddCatNamespaceToName(Schema.DefaultConcreteType);
			}
			ensure(Schemas.Find(Schema.Name) == nullptr);
			Schemas.Add(Schema.Name, Schema);
		}

		TArray<FName> Order;
		TArray<FName> CyclicNodes;
		if (FName ProblemNode, ProblemParent; !BuildSchemaLoadOrder(Schemas, Order, ProblemNode, ProblemParent, CyclicNodes))
		{
#if !NO_LOGGING
			UE_CLOGF(!ProblemNode.IsNone(), LogMetaSound, Display, "LoadChannelAgosticDataSchemas: Error failed to find parent '%ls' in schema '%ls'", 
				*ProblemParent.ToString(), *ProblemNode.ToString());	
			
			// Log each cyclic.
			if (CyclicNodes.Num() > 0)
			{
				auto WalkCycle = [&Schemas](FName Node) -> TArray<FName>
				{
					TArray<FName> Cycles;
					TSet<FName> Seen;
					while (!Seen.Contains(Node))
					{
						Cycles.Add(Node); 
						Seen.Add(Node);
						Node = Schemas[Node].BaseType;
					}
					return Cycles;
				};
				for (FName i : CyclicNodes)
				{
					TArray<FName> Cyclic = WalkCycle(i);
					UE_LOGF(LogMetaSound, Error, "LoadChannelAgosticDataSchemas: Found cyclic loop in data schema '%ls'", 
						*FString::JoinBy(Cyclic, TEXT(" -> "), [](const FName Name){ return Name.ToString(); }));
				}
			}
#endif // !NO_LOGGING

			return {};
		}

		// Names already registered are skipped so multiple data sources and the load-once Ensure path never double-register.
		// Dropping them here also means a repeated schema cannot override what the registries already hold for it.
		for (typename TMap<FName, SchemaType>::TIterator It = Schemas.CreateIterator(); It; ++It)
		{
			if (Audio::GetChannelRegistry().FindChannel(It.Key()))
			{
				It.RemoveCurrent();
			}
		}

		const FName FamilyDataTypeName = GetMetasoundDataTypeName<CppDataType>();
		const FName FamilyDefault = GetPolymorphicDefaultConcreteDataTypeName<CppDataType>();
		ClearInvalidDefaultConcreteTypes(Schemas, FamilyDataTypeName, FamilyDefault);

		// The channel registry marks a default on the child, and the schemas name it on the parent. A parent from an earlier
		// registration is not in this batch, so its default comes from the data type registry.
		auto IsParentsDefault = [&Schemas, FamilyDataTypeName, FamilyDefault](const SchemaType& InSchema)
		{
			if (const SchemaType* Parent = Schemas.Find(InSchema.BaseType))
			{
				return Parent->DefaultConcreteType == InSchema.Name;
			}
			if (InSchema.BaseType == FamilyDataTypeName)
			{
				return FamilyDefault == InSchema.Name;
			}
			Metasound::Frontend::FDataTypeRegistryInfo ParentInfo;
			return Metasound::Frontend::IDataTypeRegistry::Get().GetDataTypeInfo(InSchema.BaseType, ParentInfo)
				&& (ParentInfo.DefaultConcreteDataTypeName == InSchema.Name);
		};

		TArray<FName> Registered;
		Registered.Reserve(Order.Num());
		for (const FName i : Order)
		{
			const SchemaType* Schema = Schemas.Find(i);
			if (!Schema)
			{
				continue;
			}
			AddCatDataFormat<SchemaType, CppChannelType, CppDataType>(*Schema, IsParentsDefault(*Schema));
			Registered.Add(i);
		}

		return Registered;
	}

	// A discrete format that names a speaker the list lacks, or gives a speaker a different role, is not registered, and
	// neither is anything below it. The rest take each speaker's direction from the list where they leave it unset.
	static TArray<FCatDiscreteDataSchema> ResolveDiscreteSpeakers(TConstArrayView<FCatDiscreteDataSchema> InSchemas)
	{
		auto IsBed = [](const FCatDiscreteDataSchema& InSchema) { return !InSchema.Speakers.IsEmpty(); };
		const bool bHasNoSpeakerList = CatSpeakerListPrivate::GetSpeakers().IsEmpty() && Algo::AnyOf(InSchemas, IsBed);
		UE_CLOGF(bHasNoSpeakerList, LogMetaSound, Error, "The CAT speaker list is empty, so no discrete format with speakers is registered. A schema set asset saved before the list existed needs the CatChannelSchemaMigration commandlet re-run.");

		TArray<FCatDiscreteDataSchema> Resolved;
		TSet<FName> Rejected;
		for (const FCatDiscreteDataSchema& InSchema : InSchemas)
		{
			if (bHasNoSpeakerList && IsBed(InSchema))
			{
				Rejected.Add(AddCatNamespaceToName(InSchema.Name));
				continue;
			}

			FCatDiscreteDataSchema Schema = InSchema;
			bool bIsValid = true;
			for (FCatDiscreteChannel& Speaker : Schema.Speakers)
			{
				const FCatSpeakerSchema* Listed = FindCatSpeaker(Speaker.ID);
				if (!Listed)
				{
					UE_LOGF(LogMetaSound, Error, "CAT format '%ls' names speaker '%ls', which is not in the speaker list; the format is not registered.",
						*Schema.Name.ToString(), *Speaker.ID.ToString());
					bIsValid = false;
					continue;
				}
				if (Speaker.AzimuthDegrees == FCatDiscreteChannel::UnsetDegrees)
				{
					Speaker.AzimuthDegrees = Listed->bIsSpatialized ? Listed->AzimuthDegrees : 0.f;
				}
				if (Speaker.ElevationDegrees == FCatDiscreteChannel::UnsetDegrees)
				{
					Speaker.ElevationDegrees = Listed->bIsSpatialized ? Listed->ElevationDegrees : 0.f;
				}
			}

			if (bIsValid)
			{
				Resolved.Add(MoveTemp(Schema));
			}
			else
			{
				Rejected.Add(AddCatNamespaceToName(Schema.Name));
			}
		}

		for (bool bRemovedAny = !Rejected.IsEmpty(); bRemovedAny;)
		{
			bRemovedAny = false;
			for (int32 Index = Resolved.Num() - 1; Index >= 0; --Index)
			{
				if (Rejected.Contains(AddCatNamespaceToName(Resolved[Index].BaseType)))
				{
					Rejected.Add(AddCatNamespaceToName(Resolved[Index].Name));
					Resolved.RemoveAt(Index);
					bRemovedAny = true;
				}
			}
		}
		return Resolved;
	}

	TArray<FName> RegisterCatSchemas(const FCatSchemaSet& InSchemas, TArray<FName>& OutRegisteredSpeakers)
	{
		OutRegisteredSpeakers.Append(RegisterCatSpeakers(InSchemas.Speakers));
		const TArray<FCatDiscreteDataSchema> Discrete = ResolveDiscreteSpeakers(InSchemas.Discrete);

		TArray<FName> Registered;
		// Families register in dependency order (a Composite can reference Discrete/Soundfield bases).
		Registered.Append(RegisterCatSchemaFamily<FCatDiscreteDataSchema,	FMetasoundDiscreteChannelTypeFamily,	FDiscreteChannelAgnosticType>(	Discrete));
		Registered.Append(RegisterCatSchemaFamily<FCatSoundfieldDataSchema,	FMetasoundSoundfieldChannelTypeFamily,	FSoundfieldChannelAgnosticType>(InSchemas.Soundfield));
		Registered.Append(RegisterCatSchemaFamily<FCatCompositeDataSchema,	FMetasoundCompositeChannelTypeFamily,	FCompositeChannelAgnosticType>(	InSchemas.Composite));
		return Registered;
	}

	void DeserializeCatSchemasFromJson(
		const FString& InContentPath,
		TArray<FCatDiscreteDataSchema>& OutDiscrete,
		TArray<FCatSoundfieldDataSchema>& OutSoundfield,
		TArray<FCatCompositeDataSchema>& OutComposite)
	{
		const FString SchemaPath = InContentPath / TEXT("Schemas") / TEXT("ChannelAgnostic");
		OutDiscrete		= DeserializeSchemasFromJson<FCatDiscreteDataSchema,		FMetasoundDiscreteChannelTypeFamily>(	SchemaPath / TEXT("Discrete"));
		OutSoundfield	= DeserializeSchemasFromJson<FCatSoundfieldDataSchema,	FMetasoundSoundfieldChannelTypeFamily>(	SchemaPath / TEXT("Soundfield"));
		OutComposite	= DeserializeSchemasFromJson<FCatCompositeDataSchema,	FMetasoundCompositeChannelTypeFamily>(	SchemaPath / TEXT("Composite"));
	}

	TArray<FCatSpeakerSchema> DeserializeCatSpeakersFromJson(const FString& InContentPath)
	{
		const FString File = InContentPath / TEXT("Schemas") / TEXT("ChannelAgnostic") / TEXT("Speakers.json");
		FCatSpeakerList List;
		TUniquePtr<FArchive> Reader = TUniquePtr<FArchive>(IFileManager::Get().CreateFileReader(*File));
		// Cooked targets that do not stage loose schema JSON land here too; formats that need the list report it when they resolve.
		UE_CLOGF(!Reader, LogMetaSound, Display, "No CAT speaker list at [%ls].", *File);
		if (Reader)
		{
			TJsonStructDeserializerBackend<DefaultCharType> Backend(*Reader);
			if (!FStructDeserializer::Deserialize(List, Backend))
			{
				UE_LOGF(LogMetaSound, Error, "Failed to load the CAT speaker list. File=%ls, LastError=%ls", *File, *Backend.GetLastErrorMessage());
				return {};
			}
		}
		return MoveTemp(List.Speakers);
	}

	static TArray<FName> LoadChannelAgnosticDataSchemasFromJson(const FString& InContentPath, TArray<FName>& OutRegisteredSpeakers)
	{
		// Legacy loose-JSON source: deserialize each family, then funnel through the source-agnostic
		// RegisterCatSchemas keystone (the same path the cooked-asset and test sources use).
		TArray<FCatDiscreteDataSchema>		Discrete;
		TArray<FCatSoundfieldDataSchema>	Soundfield;
		TArray<FCatCompositeDataSchema>		Composite;
		DeserializeCatSchemasFromJson(InContentPath, Discrete, Soundfield, Composite);
		const TArray<FCatSpeakerSchema> Speakers = DeserializeCatSpeakersFromJson(InContentPath);

		const FCatSchemaSet SchemaSet{ Discrete, Soundfield, Composite, Speakers };
		TArray<FName> LoadedSchemas = RegisterCatSchemas(SchemaSet, OutRegisteredSpeakers);
		UE_LOGF(LogMetaSound, Display, "LoadChannelAgosticDataSchemas: Loaded %d schemas and %d speakers from [%ls]", LoadedSchemas.Num(),
			OutRegisteredSpeakers.Num(), *InContentPath);

		return LoadedSchemas;
	}

	TArray<FName> LoadChannelAgnosticDataSchemas(const FString& InContentPath)
	{
		TArray<FName> RegisteredSpeakers;
		return LoadChannelAgnosticDataSchemasFromJson(InContentPath, RegisteredSpeakers);
	}

	void UnloadChannelAgnosticDataSchemas(const TArray<FName>& InSchemas)
	{
		for (const FName i : InSchemas)
		{
			Frontend::IDataTypeRegistry::Get().UnregisterDataType(i);
			Audio::GetChannelRegistry().UnregisterType(i);
		}
	}

	namespace ChannelAgnosticDataSchemasPrivate
	{
		// If non-empty, overrides the directory the CAT JSON schemas are loaded from. Point this
		// at a nonexistent path to simulate the schema content not deploying (which exercises the
		// hardcoded default-format failsafe in EnsureDefaultTypesRegistered). Used by tests and as
		// a repro/diagnostic aid for the undeployed-data case. Stays a free static (and not part of
		// the load state below) because it is a console-variable binding -- inherently process-global.
		static FString GSchemaContentPathOverride;
		static FAutoConsoleVariableRef CVarSchemaContentPathOverride(
			TEXT("au.metasound.cat.SchemaContentPathOverride"),
			GSchemaContentPathOverride,
			TEXT("If non-empty, overrides the directory the Channel Agnostic Type (CAT) JSON schemas are loaded from. Point at a nonexistent path to simulate schemas not deploying and exercise the hardcoded default-format failsafe."),
			ECVF_Default);

		// Kill switch for the startup schema load. Read once, so set it in config or on the command line.
		static bool bLoadCatSchemas = true;
		static FAutoConsoleVariableRef CVarLoadCatSchemas(
			TEXT("au.MetaSound.Cat.LoadSchemas"),
			bLoadCatSchemas,
			TEXT("When true (default), the Channel Agnostic Type (CAT) formats are loaded at startup. When false, only the built-in default format is registered."),
			ECVF_Default);

		static FString GetSchemaContentPath()
		{
			if (!GSchemaContentPathOverride.IsEmpty())
			{
				return GSchemaContentPathOverride;
			}

			if (const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("Metasound")); Plugin.IsValid())
			{
				return Plugin->GetContentDir();
			}

			// Some targets don't appear to return the plugin, so fall back to this.
			return FPaths::Combine(FPaths::EnginePluginsDir(), TEXT("Runtime/Metasound/Content"));
		}

		// Owns the once-only CAT schema load behind a single accessor. The provider crosses the module
		// boundary: MetasoundFrontend can't load a UDataAsset, so the Engine-aware module installs a
		// callback supplying the schema data, used instead of the loose-JSON source when present.
		class FCatSchemaLoadState
		{
		public:
			static FCatSchemaLoadState& Get()
			{
				static FCatSchemaLoadState Instance;
				return Instance;
			}

			void SetProvider(FCatSchemaProvider InProvider)
			{
				Provider = MoveTemp(InProvider);

				// A load that ran before the provider existed and found nothing mustn't lock the provider out.
				if (Provider && bLoaded && LoadedNames.IsEmpty())
				{
					UnregisterCatSpeakers(LoadedSpeakers);
					LoadedSpeakers.Reset();
					bLoaded = false;
				}
			}

			void EnsureLoaded()
			{
				// Reached from two places -- MetasoundEngine's StartupModule and the lazy
				// default-format path (which the loc gather hits early, since it force-loads all plugins).
				// Load exactly once so neither ordering double-registers the types (tripping the
				// DefaultChild / bitmask asserts); the flag is set before loading so re-entrant calls no-op.
				if (bLoaded)
				{
					return;
				}
				bLoaded = true;

				if (!bLoadCatSchemas)
				{
					UE_LOGF(LogMetaSound, Display, "au.MetaSound.Cat.LoadSchemas is off; skipping the CAT schema load.");
					return;
				}

				// An installed provider (the cooked schema asset) is the only source, so a bad asset can't hide
				// behind the JSON. Without one, as in engine-less programs, load the loose JSON. The Provided*
				// arrays own the data backing the FCatSchemaSet views, so nothing dangles.
				if (Provider)
				{
					TArray<FCatDiscreteDataSchema>		ProvidedDiscrete;
					TArray<FCatSoundfieldDataSchema>	ProvidedSoundfield;
					TArray<FCatCompositeDataSchema>		ProvidedComposite;
					TArray<FCatSpeakerSchema>			ProvidedSpeakers;
					if (Provider(ProvidedDiscrete, ProvidedSoundfield, ProvidedComposite, ProvidedSpeakers))
					{
						const FCatSchemaSet ProvidedSchemas{ ProvidedDiscrete, ProvidedSoundfield, ProvidedComposite, ProvidedSpeakers };
						LoadedNames = RegisterCatSchemas(ProvidedSchemas, LoadedSpeakers);
						UE_LOGF(LogMetaSound, Display, "EnsureChannelAgnosticDataSchemasLoaded: Loaded %d schemas from provider.", LoadedNames.Num());
					}
				}
				else
				{
					LoadedNames = LoadChannelAgnosticDataSchemasFromJson(GetSchemaContentPath(), LoadedSpeakers);
				}
			}

			void UnloadAll()
			{
				if (bLoaded)
				{
					UnloadChannelAgnosticDataSchemas(LoadedNames);
					UnregisterCatSpeakers(LoadedSpeakers);
					LoadedNames.Reset();
					LoadedSpeakers.Reset();
					bLoaded = false;
				}
			}

		private:
			bool bLoaded = false;
			TArray<FName> LoadedNames;
			TArray<FName> LoadedSpeakers;
			FCatSchemaProvider Provider;
		};
	}

	void EnsureChannelAgnosticDataSchemasLoaded()
	{
		ChannelAgnosticDataSchemasPrivate::FCatSchemaLoadState::Get().EnsureLoaded();
	}

	void SetCatSchemaProvider(FCatSchemaProvider InProvider)
	{
		ChannelAgnosticDataSchemasPrivate::FCatSchemaLoadState::Get().SetProvider(MoveTemp(InProvider));
	}

	void UnloadAllChannelAgnosticDataSchemas()
	{
		ChannelAgnosticDataSchemasPrivate::FCatSchemaLoadState::Get().UnloadAll();
	}

	// Put these here for now.
	FName AddNamespaceToName(const FName InDatatype, const FName InNamespace)
	{
		if (InNamespace != InDatatype && !InDatatype.ToString().StartsWith(InNamespace.ToString()))
		{
			return *FString::Printf(TEXT("%s%s"), *InNamespace.ToString(), *InDatatype.ToString());
		}
		return InDatatype;
	}

	FName AddCatNamespaceToName(const FName InDatatype)
	{
		static const FName Cat(TEXT("Cat:"));
		return AddNamespaceToName(InDatatype, Cat);
	}
}

#undef LOCTEXT_NAMESPACE
