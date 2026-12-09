// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#ifdef WITH_NNE_RUNTIME_COREML

#include "NNERuntimeCoreMLModel.h"

#include "CoreMinimal.h"
#include "NNEModelData.h"
#include "NNERuntimeCoreML.h"
#include "NNERuntimeCoreMLLog.h"
#include "NNERuntimeCoreMLModelData.h"
#include "NNERuntimeCoreMLHelper.h"

#if PLATFORM_MAC
#include "Mac/MacSystemIncludes.h"
#endif

#if defined(__APPLE__)
#import <Foundation/Foundation.h>
#import <CoreML/CoreML.h>

#include "Apple/ScopeAutoreleasePool.h"
#include "Apple/AppleStringUtils.h"

@interface CoreMLInputWrapper : NSObject<MLFeatureProvider>
@property (readwrite, nonatomic, retain) NSMutableDictionary<NSString*, MLFeatureValue*>* featureByNames;
@end

@implementation CoreMLInputWrapper
- (void)dealloc {
	[_featureByNames release];
	[super dealloc];
}
- (NSSet<NSString*>*) featureNames {
	NSSet* set = [NSSet setWithArray:_featureByNames.allKeys];
	return set;
}
- (nullable MLFeatureValue*) featureValueForName: (NSString*) featureName {
	MLFeatureValue* value = _featureByNames[featureName];
	return value;
}
@end

#endif // defined(__APPLE__)

namespace UE::NNERuntimeCoreML::Private
{

namespace Detail
{
#if defined(__APPLE__)

	static MLComputeUnits GetComputeUnits(EComputeDevice ComputeDevice)
	{
		switch(ComputeDevice)
		{
			case EComputeDevice::CPU: return MLComputeUnitsCPUOnly;
			case EComputeDevice::GPU: return MLComputeUnitsCPUAndGPU;
			case EComputeDevice::NPU: return MLComputeUnitsCPUAndNeuralEngine;
			default: checkNoEntry();  return MLComputeUnitsCPUOnly;
		}
	}

	ENNETensorDataType GetTypeFromMultiArrayDataType(MLMultiArrayDataType Type)
	{
		switch(Type)
		{
			case MLMultiArrayDataTypeInt32:		return ENNETensorDataType::Int32;
			case MLMultiArrayDataTypeFloat16:	return ENNETensorDataType::Half;
			case MLMultiArrayDataTypeFloat32:	return ENNETensorDataType::Float;
			case MLMultiArrayDataTypeFloat64:	return ENNETensorDataType::Double;
			default:
				return ENNETensorDataType::None;
		}
	}

	MLMultiArrayDataType GetMultiArrayDataTypeFromType(ENNETensorDataType Type)
	{
		switch(Type)
		{
			case ENNETensorDataType::Int32:		return MLMultiArrayDataTypeInt32;
			case ENNETensorDataType::Half:		return MLMultiArrayDataTypeFloat16;
			case ENNETensorDataType::Float:		return MLMultiArrayDataTypeFloat32;
			case ENNETensorDataType::Double:	return MLMultiArrayDataTypeFloat64;
			default:
				// This function should only ever be called with the result of GetTypeFromMultiArrayDataType(),
				// therefore all cases should be covered.
				checkNoEntry();
				return MLMultiArrayDataTypeFloat32;
		}
	}

	MLMultiArray* CreateMLMultiArray(const NNE::FTensorShape& TensorShape, ENNETensorDataType DataType, void* Data, NSError*& Error)
	{
		check(DataType != ENNETensorDataType::None);
		check(Data);

		TArray<int64, TInlineAllocator<NNE::FTensorShape::MaxRank>> StridesData;
		int64 OngoingStride = 1;
		const int32 Rank = TensorShape.Rank();
		
		check(Rank > 0);
		StridesData.SetNum(Rank);
		for (int32 i = Rank-1; i >= 0 ; --i)
		{
			int32 DimSize = static_cast<int32>(TensorShape.GetData()[i]);
			
			StridesData[i] = OngoingStride;
			OngoingStride *= DimSize;
		}
		check(OngoingStride == TensorShape.Volume());
		
		NSMutableArray* NSShape = [NSMutableArray arrayWithCapacity:Rank];
		NSMutableArray* NSStrides = [NSMutableArray arrayWithCapacity:Rank];
		for (int32 i = 0; i < Rank ; ++i)
		{
			int32 DimSize = static_cast<int32>(TensorShape.GetData()[i]);
			int64 DimStride = StridesData[i];
			
			[NSShape addObject:[NSNumber numberWithInt:DimSize]];
			[NSStrides addObject:[NSNumber numberWithLongLong:DimStride]];
		}
		const MLMultiArrayDataType MLDataType = Detail::GetMultiArrayDataTypeFromType(DataType);
		MLMultiArray* DenseOutputMultiArray = [[[MLMultiArray alloc]  initWithDataPointer:Data 
														shape:NSShape
														dataType:MLDataType
														strides:NSStrides
														deallocator:^(void * _Nonnull bytes) {}
														error: &Error]
													autorelease];
		return DenseOutputMultiArray;
	}

	bool IsMLMultiArrayDense(MLMultiArray *MultiArray) 
	{
		check(MultiArray);

		NSArray<NSNumber*>* Shape = MultiArray.shape;
		NSArray<NSNumber*>* Strides = MultiArray.strides;
		const NSUInteger Rank = Shape.count;
		check(Strides.count == Rank);

		NSInteger ExpectedStride = 1;
		for (NSInteger i = static_cast<NSInteger>(Rank) - 1; i >= 0; --i) 
		{
			if (Strides[i].integerValue != ExpectedStride) 
			{
				return false;
			}
			ExpectedStride *= Shape[i].integerValue;
		}

		return true;
	}

	template<typename T> TArray<T, TInlineAllocator<NNE::FTensorShape::MaxRank>> GetShapeDataFromNSArray(const NSArray<NSNumber*>* Shape)
	{
		TArray<T, TInlineAllocator<NNE::FTensorShape::MaxRank>> Data;
		for(NSNumber* Dim in Shape)
		{
			Data.Emplace(static_cast<T>(Dim.intValue));
		}
		return Data;
	}

	bool GetTensorDescFromMLDescription(
		TArray<NNE::FTensorDesc>& OutTensorDescs,
		bool& bOutAllTensorDescsValid,
		const TArray<FString>& FeatureNames,
		const NSDictionary<NSString*, MLFeatureDescription*>* FeatureDictionary, 
		const bool AreUndefinedShapesAnError, 
		const FString& Context)
	{
		OutTensorDescs.Reset();
		bOutAllTensorDescsValid = true;
		
		if (FeatureDictionary == nil)
		{
			UE_LOGF(LogNNERuntimeCoreML, Error, "Invalid feature dictionary for model %ls. Was nil expecting a valid dictionary.", *Context);
			return false;
		}
		uint64 FeatureDictionaryCount = FeatureDictionary.count;
		if (FeatureDictionaryCount != static_cast<uint64>(FeatureNames.Num()))
		{
			UE_LOGF(LogNNERuntimeCoreML, Error, "Feature name count of %i doesn't match feature count of %llu for model %ls.", FeatureNames.Num(), FeatureDictionaryCount, *Context);
			return false;
		}

		for (const FString& FeatureName : FeatureNames)
		{
			NSString* NSFeatureName = [NSString stringWithFString:FeatureName];
			MLFeatureDescription* FeatureDescription = FeatureDictionary[NSFeatureName];
			if (FeatureDescription == nil)
			{
				UE_LOGF(LogNNERuntimeCoreML, Error, "Couldn't find feature of name %ls in model %ls", *FeatureName, *Context);
				return false;
			}
			
			if (FeatureDescription.optional)
			{
				UE_LOGF(LogNNERuntimeCoreML, Error, "Optional feature are not supported but %ls feature %ls is optional.", *Context, *FeatureName);
				OutTensorDescs.Reset();
				return false;
			}
			if (FeatureDescription.type != MLFeatureTypeMultiArray)
			{
				UE_LOGF(LogNNERuntimeCoreML, Error, "Plugin is experimental: Only MultiArray are supported at the moment but %ls feature %ls is not", *Context, *FeatureName);
				OutTensorDescs.Reset();
				return false;
			}

			TArray<int32, TInlineAllocator<NNE::FTensorShape::MaxRank>> SymbolicShapeData;
			MLMultiArrayShapeConstraint* ShapeConstraint = FeatureDescription.multiArrayConstraint.shapeConstraint;
			bool bShapeFound = false;
			switch(ShapeConstraint.type)
			{
				case MLMultiArrayShapeConstraintTypeEnumerated:
				{
					NSArray<NSArray<NSNumber*>*>* EnumeratedShapes = ShapeConstraint.enumeratedShapes;
					if (EnumeratedShapes.count == 0)
					{
						break;
					}
					SymbolicShapeData = GetShapeDataFromNSArray<int32>(EnumeratedShapes[0]);
					for(NSArray<NSNumber*>* Shape in EnumeratedShapes)
					{
						const int32 Rank = static_cast<int32>(Shape.count);
						if (Rank != SymbolicShapeData.Num())
						{
							UE_LOGF(LogNNERuntimeCoreML, Error, "The enumeratedShapes of %ls feature %ls have different number of dimensions, which is not supported", *Context, *FeatureName);
							OutTensorDescs.Reset();
							return false;
						}
						for(int32 RankIndex = 0; RankIndex < Rank; ++RankIndex)
						{
							if(SymbolicShapeData[RankIndex] != static_cast<int32>(Shape[RankIndex].intValue))
							{
								SymbolicShapeData[RankIndex] = -1;
							}
						}
					}
					bShapeFound = true;
				}
					break;
				case MLMultiArrayShapeConstraintTypeRange:
				{
					NSArray<NSValue*>* Ranges = ShapeConstraint.sizeRangeForDimension;
					if (Ranges.count == 0)
					{
						break;
					}
					for(NSValue *RangeValue in Ranges)
					{
						const NSRange Range = RangeValue.rangeValue;
						const int32 Length = static_cast<int32>(Range.length);
						if(Length == 1)
						{
							const int32 Dim = static_cast<int32>(Range.location);
							SymbolicShapeData.Add(Dim);
						}
						else
						{
							SymbolicShapeData.Add(-1);
						}
					}
					bShapeFound = true;
				}
					break;
				case MLMultiArrayShapeConstraintTypeUnspecified:
				default:
					break;
			}

			if (!bShapeFound)
			{
				if (AreUndefinedShapesAnError)
				{
					UE_LOGF(LogNNERuntimeCoreML, Error, "MultiArray features need to define a shape but %ls feature %ls does not", *Context, *FeatureName);
					OutTensorDescs.Reset();
					return false;
				}
				else
				{
					bOutAllTensorDescsValid = false;
				}
			}

			const ENNETensorDataType DataType = GetTypeFromMultiArrayDataType(FeatureDescription.multiArrayConstraint.dataType);
			if (DataType == ENNETensorDataType::None)
			{
				UE_LOGF(LogNNERuntimeCoreML, Error, "DataType of %ls feature %ls is not supported", *Context, *FeatureName);
				OutTensorDescs.Reset();
				return false;
			}
			const NNE::FSymbolicTensorShape SymbolicShape = NNE::FSymbolicTensorShape::Make(SymbolicShapeData);
			const NNE::FTensorDesc SymbolicTensor = NNE::FTensorDesc::Make(FeatureName, SymbolicShape, DataType);
			
			OutTensorDescs.Emplace(SymbolicTensor);
		}
		
		return true;
	}
#endif // defined(__APPLE__)
} // namespace Detail

FModelInstanceCoreML::FModelInstanceCoreML()
{
#if defined(__APPLE__)
	CoreMLModelInstance = nil;
#endif // defined(__APPLE__)
}

FModelInstanceCoreML::~FModelInstanceCoreML()
{
#if defined(__APPLE__)
	[CoreMLModelInstance release];
#endif // defined(__APPLE__)
}

TConstArrayView<NNE::FTensorDesc> FModelInstanceCoreML::GetInputTensorDescs() const
{
	return InputTensorDescs;
}

TConstArrayView<NNE::FTensorDesc> FModelInstanceCoreML::GetOutputTensorDescs() const
{
	if(bOutputTensorDescsValid)
	{
		return OutputTensorDescs;	
	}
	return {};
}

TConstArrayView<NNE::FTensorShape> FModelInstanceCoreML::GetInputTensorShapes() const
{
	return InputTensorShapes;
}

TConstArrayView<NNE::FTensorShape> FModelInstanceCoreML::GetOutputTensorShapes() const
{
	return OutputTensorShapes;
}

FModelInstanceCoreML::ESetInputTensorShapesStatus FModelInstanceCoreML::SetInputTensorShapes(TConstArrayView<NNE::FTensorShape> InInputShapes)
{
	InputTensorShapes.Reset(InInputShapes.Num());
	OutputTensorShapes.Reset();

	if (InInputShapes.Num() != InputTensorDescs.Num())
	{
		UE_LOGF(LogNNERuntimeCoreML, Error, "Number of input shapes does not match number of input tensors");
		return ESetInputTensorShapesStatus::Fail;
	}

	for (int32 i = 0; i < InInputShapes.Num(); ++i)
	{
		const NNE::FTensorDesc SymbolicDesc = InputTensorDescs[i];
		if (!InInputShapes[i].IsCompatibleWith(SymbolicDesc.GetShape()))
		{
			UE_LOGF(LogNNERuntimeCoreML, Error, "Input shape does not match input tensor %ls of index %d", *SymbolicDesc.GetName(), i);
			return ESetInputTensorShapesStatus::Fail;
		}
	}
		
	InputTensorShapes = InInputShapes;

	// Setup output shapes only if all model symbolic output shapes are concretes, otherwise it will be set during inference.
	for (NNE::FTensorDesc SymbolicTensorDesc : GetOutputTensorDescs())
	{
		if (SymbolicTensorDesc.GetShape().IsConcrete())
		{
			NNE::FTensorShape TensorShape = NNE::FTensorShape::MakeFromSymbolic(SymbolicTensorDesc.GetShape());
			OutputTensorShapes.Emplace(TensorShape);
		}
	}
	if (OutputTensorShapes.Num() != OutputTensorDescs.Num())
	{
		OutputTensorShapes.Reset();
	}

	return ESetInputTensorShapesStatus::Ok;
}

FModelInstanceCoreML::ERunSyncStatus FModelInstanceCoreML::RunSync(TConstArrayView<NNE::FTensorBindingCPU> InInputBindings, TConstArrayView<NNE::FTensorBindingCPU> InOutputBindings)
{
#if defined(__APPLE__)
	SCOPED_AUTORELEASE_POOL;
	
	if (InputTensorShapes.IsEmpty())
	{
		UE_LOGF(LogNNERuntimeCoreML, Error, "Input shapes are not set, please call SetInputTensorShapes.");
		return ERunSyncStatus::Fail;
	}

	check(InputTensorDescs.Num() == InputTensorShapes.Num());

	if (InInputBindings.Num() != InputTensorDescs.Num())
	{
		UE_LOGF(LogNNERuntimeCoreML, Error, "Input bindings need to match input tensor descriptor count (got %d, expected %d).", InInputBindings.Num(), InputTensorDescs.Num());
		return ERunSyncStatus::Fail;
	}

	if (!InOutputBindings.IsEmpty() && InOutputBindings.Num() != OutputTensorDescs.Num())
	{
		UE_LOGF(LogNNERuntimeCoreML, Error, "Output binding can be empty or needs to match output feature count (got %d, expected %d).", InOutputBindings.Num(), OutputTensorDescs.Num());
		return ERunSyncStatus::Fail;
	}
	
	NSMutableDictionary<NSString*, MLFeatureValue*>* InputFeatureValueByNames = [NSMutableDictionary dictionaryWithCapacity:InInputBindings.Num()];
	
	for (int32 i = 0; i < InputTensorDescs.Num(); ++i)
	{
		if (!InInputBindings[i].Data)
		{
			UE_LOGF(LogNNERuntimeCoreML, Error, "Input binding of %ls is null.", *InputTensorDescs[i].GetName());
			return ERunSyncStatus::Fail;
		}
		const uint64 MinBufferSize = InputTensorShapes[i].Volume() * NNE::GetTensorDataTypeSizeInBytes(InputTensorDescs[i].GetDataType());
		if (InInputBindings[i].SizeInBytes < MinBufferSize)
		{
			UE_LOGF(LogNNERuntimeCoreML, Error, 
				    "Input binding of %ls is to small. Required %lu got %lu.", 
					*InputTensorDescs[i].GetName(), MinBufferSize, InInputBindings[i].SizeInBytes);
			return ERunSyncStatus::Fail;
		}
		NSError* ErrorCreatingInput = nil;
		MLMultiArray* InputMultiArray = Detail::CreateMLMultiArray(
			InputTensorShapes[i], 
			InputTensorDescs[i].GetDataType(), 
			InInputBindings[i].Data, 
			ErrorCreatingInput
		);
		if (InputMultiArray == nil)
		{
			FString Error = [ErrorCreatingInput localizedDescription];
			UE_LOGF(LogNNERuntimeCoreML, Error, "Failed to create input tensor '%ls' with error: %ls", *InputTensorDescs[i].GetName(), *Error);
			return ERunSyncStatus::Fail;
		}

		[InputFeatureValueByNames setObject:[MLFeatureValue featureValueWithMultiArray:InputMultiArray] forKey:[NSString stringWithFString:InputTensorDescs[i].GetName()]];
	}
	
	CoreMLInputWrapper* InputFeatureProvider = [[[CoreMLInputWrapper alloc] init] autorelease];
	InputFeatureProvider.featureByNames = InputFeatureValueByNames;

	// Set PredictionOptions.outputBackings if possible to allow for zero copy outputs
	MLPredictionOptions* PredictionOptions = [[[MLPredictionOptions alloc] init] autorelease];
	NSMutableDictionary<NSString*, id>* OutputBackingsByNames = [NSMutableDictionary dictionaryWithCapacity:InOutputBindings.Num()];
	if (!InOutputBindings.IsEmpty() && OutputTensorShapes.Num() == InOutputBindings.Num())
	{
		check(OutputTensorShapes.Num() == OutputTensorDescs.Num());
		for (int32 i = 0; i < InOutputBindings.Num(); i++)
		{
			const uint64 MinBufferSize = OutputTensorShapes[i].Volume() * NNE::GetTensorDataTypeSizeInBytes(OutputTensorDescs[i].GetDataType());
			if (!InOutputBindings[i].Data || InOutputBindings[i].SizeInBytes < MinBufferSize)
			{
				continue;
			}
			NSError* ErrorCreatingOutput = nil;
			MLMultiArray* OutputMultiArray = Detail::CreateMLMultiArray(
				OutputTensorShapes[i],
				OutputTensorDescs[i].GetDataType(),
				InOutputBindings[i].Data,
				ErrorCreatingOutput
			);
			if (OutputMultiArray == nil)
			{
				FString Error = [ErrorCreatingOutput localizedDescription];
				UE_LOGF(LogNNERuntimeCoreML, Display, "Failed to create output tensor '%ls' with error: %ls. Falling back to copying the result", *OutputTensorDescs[i].GetName(), *Error);
				continue;
			}
			NSString* TensorName = [NSString stringWithFString:OutputTensorDescs[i].GetName()];
			MLFeatureDescription* FeatureDescription = CoreMLModelInstance.modelDescription.outputDescriptionsByName[TensorName];
			if ([FeatureDescription isAllowedValue:[MLFeatureValue featureValueWithMultiArray:OutputMultiArray]])
			{
				[OutputBackingsByNames setObject:OutputMultiArray forKey:TensorName];
			}
		}
		if (@available(macOS 11, iOS 16, *))
		{
			[PredictionOptions setOutputBackings:OutputBackingsByNames];
		}
	}
	
	// Running inference
	NSError* ErrorRunningInference = nil;
	id<MLFeatureProvider> OutFeatureProvider = [CoreMLModelInstance predictionFromFeatures:InputFeatureProvider options:PredictionOptions error:&ErrorRunningInference];
	if (OutFeatureProvider == nil)
	{
		FString Error = [ErrorRunningInference localizedDescription];
		UE_LOGF(LogNNERuntimeCoreML, Error, "Failed to run inference (%ls)", *Error);
		return ERunSyncStatus::Fail;
	}
	
	OutputTensorShapes.Reset();
	for (int32 i = 0; i < OutputTensorDescs.Num(); ++i)
	{
		NSString* FeatureName = [NSString stringWithFString:OutputTensorDescs[i].GetName()];
		MLMultiArray* OutputMultiArray = [OutFeatureProvider featureValueForName:FeatureName].multiArrayValue;
		const bool bCopyNeeded = [OutputBackingsByNames objectForKey:FeatureName] != OutputMultiArray;
		
		// Capture the shapes and data type of the output feature
		const TArray<uint32, TInlineAllocator<NNE::FTensorShape::MaxRank>> ShapeData = Detail::GetShapeDataFromNSArray<uint32>(OutputMultiArray.shape);
		const NNE::FTensorShape Shape = NNE::FTensorShape::Make(ShapeData);
		ENNETensorDataType DataType = Detail::GetTypeFromMultiArrayDataType(OutputMultiArray.dataType);
		if (DataType == ENNETensorDataType::None)
		{
			UE_LOGF(LogNNERuntimeCoreML, Error, "Output feature '%ls' has unsupported data type", *OutputTensorDescs[i].GetName());
			return ERunSyncStatus::Fail;
		}
		
		OutputTensorShapes.Emplace(Shape);
		if (!bOutputTensorDescsValid)
		{
			// We will never know what dimensions are static and what are dynamic, 
			// but at least we now know the rank and can provide the user with the OutputTensorDescs
			// where all dimensions are set to dynamic
			TArray<int32, TInlineAllocator<NNE::FTensorShape::MaxRank>> SymbolicShapeData;
			SymbolicShapeData.Init(-1, Shape.Rank());
			NNE::FSymbolicTensorShape SymbolicShape = NNE::FSymbolicTensorShape::Make(SymbolicShapeData);
			OutputTensorDescs[i] = NNE::FTensorDesc::Make(OutputTensorDescs[i].GetName(), SymbolicShape, DataType);
		}
		
		// Copy the memory buffers of the output features to user provided bindings
		if (!InOutputBindings.IsEmpty() && InOutputBindings[i].Data && bCopyNeeded)
		{
			const int32 ElementSize = NNE::GetTensorDataTypeSizeInBytes(DataType);
			
			// OutputMultiArray.count is the product of shape dimensions (logical element count, excludes stride padding)
			const uint64 LogicalSizeInBytes = static_cast<uint64>(OutputMultiArray.count) * ElementSize;

			if (InOutputBindings[i].SizeInBytes >= LogicalSizeInBytes)
			{
				bool bUseMemcopy = true;
				// transferToMultiArray is only available since MacOS 15.0 and iOS 18.0.
				// Until this becomes our minimum sdk version for building and running
				// we use a simple memcpy as a fallback
				#if defined(__MAC_OS_X_VERSION_MAX_ALLOWED) && __MAC_OS_X_VERSION_MAX_ALLOWED >= 150000 || \
					defined(__IPHONE_OS_VERSION_MAX_ALLOWED) && __IPHONE_OS_VERSION_MAX_ALLOWED >= 180000
				if (@available(macOS 15, iOS 18, *))
				{
					NSError* ErrorCreatingOutput = nil;
					MLMultiArray* DenseOutputMultiArray = Detail::CreateMLMultiArray(Shape, DataType, InOutputBindings[i].Data, ErrorCreatingOutput);
					if (ErrorCreatingOutput != nil)
					{
						FString Error = [ErrorCreatingOutput localizedDescription];
						UE_LOGF(LogNNERuntimeCoreML, Error, "Output feature '%ls' creation failed with error: %ls", *OutputTensorDescs[i].GetName(), *Error);
						return ERunSyncStatus::Fail;
					}
					[OutputMultiArray transferToMultiArray:DenseOutputMultiArray];
					bUseMemcopy = false;
				}
				#endif
				if (bUseMemcopy)
				{
					if (Detail::IsMLMultiArrayDense(OutputMultiArray))
					{
						__block bool bTensorToSmall = true;
						[OutputMultiArray getBytesWithHandler:^(const void* bytes, NSInteger size) {
							if(static_cast<uint64>(size) >= LogicalSizeInBytes)
							{
								FMemory::Memcpy(InOutputBindings[i].Data, bytes, LogicalSizeInBytes);
								bTensorToSmall = false;
							}
						}];
						if (bTensorToSmall)
						{
							UE_LOGF(LogNNERuntimeCoreML, Error, "Failed to copy output tensor '%ls' because source buffer is to small", *OutputTensorDescs[i].GetName());
							return ERunSyncStatus::Fail;
						}
					}
					else
					{
						UE_LOGF(LogNNERuntimeCoreML, Error, "Failed to copy output tensor '%ls' because the values are not contiguous. Use Mac OS 15.0 or later to support none contiguouse output tensors", *OutputTensorDescs[i].GetName());
						return ERunSyncStatus::Fail;
					}
				}
			}
		}
	}
	bOutputTensorDescsValid = true;
	
	return ERunSyncStatus::Ok;
#else // !defined(__APPLE__)
	return ERunSyncStatus::Fail;
#endif // defined(__APPLE__)
}

bool FModelInstanceCoreML::Init(TConstArrayView64<uint8> ModelData, EComputeDevice ComputeDevice)
{
	SCOPED_NAMED_EVENT_TEXT("FModelInstanceCoreML::Init", FColor::Magenta);

#if defined(__APPLE__)

	SCOPED_AUTORELEASE_POOL;

	FModelData CoreMLModelData;
	if (!CoreMLModelData.Load(ModelData))
	{
		UE_LOGF(LogNNERuntimeCoreML, Error, "Failed to read model data.");
		return false;
	}

	FString ModelPath, ErrorCompileModel;
	if (!CompileModel(CoreMLModelData.FileDataView, CoreMLModelData.FileId, CoreMLModelData.ModelType, /*bCached*/true, ModelPath, ErrorCompileModel))
	{
		UE_LOGF(LogNNERuntimeCoreML, Error, "Model compilation failed: %ls", *ErrorCompileModel);
		return false;
	}
	NSURL* ModelPathURL = [NSURL fileURLWithPath:[NSString stringWithFString:ModelPath]];

	MLModelConfiguration* ModelConfiguration = [[[MLModelConfiguration alloc] init] autorelease];
	ModelConfiguration.computeUnits = Detail::GetComputeUnits(ComputeDevice);

	// Load/specialize the model instance from the compiled model.
	NSError* ErrorLoadModel = nil;
	MLModel* ModelInstance;
	{
		SCOPED_NAMED_EVENT_TEXT("CoreML::modelWithContentsOfURL", FColor::Magenta);
		ModelInstance = [MLModel modelWithContentsOfURL:ModelPathURL configuration:ModelConfiguration error:&ErrorLoadModel];
	}
	if (ModelInstance == nil)
	{
		FString Error = [ErrorLoadModel localizedDescription];
		UE_LOGF(LogNNERuntimeCoreML, Error, "Failed to make an instance from compiled model (%ls)", *Error);
		return false;
	}

	// Get Function description
	const TArray<FFunctionDescription>& Functions = CoreMLModelData.ModelDescription.Functions;
	const FString& DefaultFunctionName = CoreMLModelData.ModelDescription.DefaultFunctionName;
	const FFunctionDescription* FunctionDescription = nullptr;
	if (DefaultFunctionName.IsEmpty())
	{
		if (!ensure(Functions.Num() == 1))
		{
			UE_LOGF(LogNNERuntimeCoreML, Error, "Model description for a single function model contains %i functions", Functions.Num());
			return false;
		}
		FunctionDescription = &Functions[0];
	}
	else
	{
		for (const FFunctionDescription& Function : Functions)
		{
			if (Function.Name == DefaultFunctionName)
			{
				FunctionDescription = &Function;
				break;
			}
		}
		if (!ensure(FunctionDescription))
		{
			UE_LOGF(LogNNERuntimeCoreML, Error, "Couldn't find function with name '%ls'", *DefaultFunctionName);
			return false;
		}
	}

	// Extract model metadata
	bool bTmpInputTensorDescsValid = false;
	if (!Detail::GetTensorDescFromMLDescription(
		InputTensorDescs,
		bTmpInputTensorDescsValid,
		FunctionDescription->InputNames,
		ModelInstance.modelDescription.inputDescriptionsByName,
		true,
		TEXT("inputs")))
	{
		return false;
	}
	if (!Detail::GetTensorDescFromMLDescription(
		OutputTensorDescs,
		bOutputTensorDescsValid,
		FunctionDescription->OutputNames,
		ModelInstance.modelDescription.outputDescriptionsByName,
		false,
		TEXT("outputs")))
	{
		return false;
	}

	// Store instance pointer and prevent it to be garbage collected.
	CoreMLModelInstance = ModelInstance;
	
	[CoreMLModelInstance retain];
	
	return true;
#else // !defined(__APPLE__)
	return false;
#endif // defined(__APPLE__)
}

TSharedPtr<FModelInstanceCoreML> FModelCoreML::CreateModelInstance(EComputeDevice ComputeDevice)
{
	TSharedPtr<FModelInstanceCoreML> ModelInstance = MakeShared<FModelInstanceCoreML>();
	bool IsModelInitialized = ModelInstance->Init(ModelData->GetView(), ComputeDevice);
	
	if (!IsModelInitialized)
	{
		UE_LOGF(LogNNERuntimeCoreML, Error, "Cannot initialize model instance");
		return TSharedPtr<FModelInstanceCoreML>();
	}

	return ModelInstance;
}

TSharedPtr<NNE::IModelInstanceCPU> FModelCoreML::CreateModelInstanceCPU()
{
	return CreateModelInstance(EComputeDevice::CPU);
}

TSharedPtr<NNE::IModelInstanceGPU> FModelCoreML::CreateModelInstanceGPU()
{
	return CreateModelInstance(EComputeDevice::GPU);
}

TSharedPtr<NNE::IModelInstanceNPU> FModelCoreML::CreateModelInstanceNPU()
{
	return CreateModelInstance(EComputeDevice::NPU);
}
	
} // namespace UE::NNERuntimeCoreML::Private

#endif // WITH_NNE_RUNTIME_COREML
