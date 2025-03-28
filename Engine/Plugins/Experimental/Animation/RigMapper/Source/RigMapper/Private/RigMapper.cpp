// Copyright Epic Games, Inc. All Rights Reserved.

#include "RigMapper.h"

#include "RigMapperDefinition.h"
#include "RigMapperLog.h"

namespace FacialRigMapping
{
	bool FRigMapper::IsValid() const
	{
		return !Nodes.IsEmpty() && !OutputNodes.IsEmpty() && OutputNodes.Num() == OutputNames.Num() && !InputNodes.IsEmpty() && InputNodes.Num() == InputNames.Num();
	}
	
	void FRigMapper::Reset()
	{
		Nodes.Empty();
    		
    	OutputNodes.Empty();
    	OutputNames.Empty();
    		
    	InputNodes.Empty();
    	InputNames.Empty();
	}
	
	bool FRigMapper::LoadDefinition(const URigMapperDefinition* Definition)
	{
		Reset();
		
		for (const FString& InputName : Definition->Inputs)
		{
			TSharedPtr<FEvalInputNode> Node = MakeShared<FEvalInputNode>(InputName);
			
			InputNodes.Add(Node);
			InputNames.Add(InputName);

			Nodes.Add(InputName, Node);
		}

		for (const FRigMapperMultiplyFeature& Feature : Definition->Features.Multiply)
		{
			Nodes.Add(Feature.Name, MakeShared<FEvalNodeMultiply>(Feature));
		}
		for (const FRigMapperWsFeature& Feature : Definition->Features.WeightedSums)
		{
			Nodes.Add(Feature.Name, MakeShared<FEvalNodeWeightedSum>(Feature));
		}
		for (const FRigMapperSdkFeature& Feature : Definition->Features.SDKs)
		{
			Nodes.Add(Feature.Name, MakeShared<FEvalNodePiecewiseLinear>(Feature));
		}

		for (const TPair<FString, FString>& Output : Definition->Outputs)
		{
			const FString OutputName = Output.Key;
			const FString LinkedNodeName = Output.Value;
			
			if (const EvalPtr* Node = Nodes.Find(LinkedNodeName))
			{
				OutputNodes.Add(*Node);
				OutputNames.Add(OutputName);
			}
		}

		if (IsValid())
		{
			for (const TPair<FString, EvalPtr>& NamedNode : Nodes)
			{
				NamedNode.Value->Initialize(Nodes);
			}
		}
		return IsValid();
	}

	bool FRigMapper::SetDirectValue(const int32 InputIndex, double Value)
	{
		if (InputNodes.IsValidIndex(InputIndex))
		{
			InputNodes[InputIndex]->SetDirect(Value);
			return true;
		}
		return false;
	}
	
	bool FRigMapper::SetDirectValue(const FString& InputName, double Value)
	{
		return SetDirectValue(InputNames.Find(InputName), Value);
	}

	TMap<FString, double> FRigMapper::GetOutputValues(bool bSkipUnset) const
	{
		TMap<FString, double> OutValues;
	
		for (int32 NodeIndex = 0; NodeIndex < OutputNodes.Num(); NodeIndex++)
		{
			double OutputValue = 0.0f;
			
			if (OutputNodes[NodeIndex]->TryGetValue(OutputValue) || !bSkipUnset)
			{
				OutValues.Add(OutputNames[NodeIndex], OutputValue);
			}
		}

		return OutValues;
	}

	const TArray<FString>& FRigMapper::GetOutputNames() const
	{
		return OutputNames;
	}

	void FRigMapper::GetOutputValuesInOrder(TArray<double>& OutValues) const
	{
		if (OutValues.Num() != OutputNodes.Num())
		{
			OutValues.Reset(OutputNodes.Num());
			OutValues.AddZeroed(OutputNodes.Num());
		}
	
		for (int32 NodeIndex = 0; NodeIndex < OutputNodes.Num(); NodeIndex++)
		{
			OutValues[NodeIndex] = OutputNodes[NodeIndex]->GetValue();
		}
	}
	
	void FRigMapper::GetOptionalOutputValuesInOrder(TArray<TOptional<double>>& OutValues) const
	{
		if (OutValues.Num() != OutputNodes.Num())
		{
			OutValues.Reset(OutputNodes.Num());
			OutValues.AddDefaulted(OutputNodes.Num());
		}
	
		for (int32 NodeIndex = 0; NodeIndex < OutputNodes.Num(); NodeIndex++)
		{
			double OutputValue;
			
			if (OutputNodes[NodeIndex]->TryGetValue(OutputValue))
			{
				OutValues[NodeIndex] = OutputValue;
			}
			else
			{
				OutValues[NodeIndex].Reset();
			}
		}
	}

	void FRigMapper::GetOptionalFloatOutputValuesInOrder(TArray<TOptional<float>>& OutValues) const
	{
		if (OutValues.Num() != OutputNodes.Num())
		{
			OutValues.Reset(OutputNodes.Num());
			OutValues.AddDefaulted(OutputNodes.Num());
		}
	
		for (int32 NodeIndex = 0; NodeIndex < OutputNodes.Num(); NodeIndex++)
		{
			double OutputValue;
			
			if (OutputNodes[NodeIndex]->TryGetValue(OutputValue))
			{
				OutValues[NodeIndex] = OutputValue;
			}
			else
			{
				OutValues[NodeIndex].Reset();
			}
		}
	}

	void FRigMapper::SetDirty() const
	{
		for (const auto& N : Nodes)
		{
			N.Value->Reset();
		}
	}

	const TArray<FString>& FRigMapper::GetInputNames() const
	{
		return InputNames;
	}
	
	FEvalNode::FEvalNode(const FString& InName):
		Name(InName)
	{
	}

	double FEvalNode::GetValue() const
	{
		double Value = 0.0f;

		TryGetValue(Value);
		return Value;
	}

	bool FEvalNode::TryGetValue(double& OutValue) const
	{
		if (!IsInitialized())
		{
			return false;
		}
		if (!CachedValue.IsSet())
		{
			if (Evaluate(OutValue))
			{
				CachedValue = OutValue;
				return true;
			}
			return false;
		}
		else
		{
			OutValue = CachedValue.GetValue();
			return true;
		}
	}

	void FEvalNode::SetDirect(double Value)
	{
		CachedValue = Value;
	}

	void FEvalNode::Reset()
	{
		CachedValue.Reset();
	}

	bool FEvalNode::IsInitialized() const
	{
		return bInitialized;
	}

	FEvalNodeWeightedSum::FEvalNodeWeightedSum(const FRigMapperWsFeature& FeatureDefinition):
		FEvalNode(FeatureDefinition.Name)
	{
		if (FeatureDefinition.Range.bHasLowerBound)
		{
			Range.SetLowerBound(TRange<double>::BoundsType(FeatureDefinition.Range.LowerBound));
		}
		if (FeatureDefinition.Range.bHasUpperBound)
		{
			Range.SetUpperBound(TRange<double>::BoundsType(FeatureDefinition.Range.UpperBound));
		}
		WeightedLinkedInputNames = FeatureDefinition.Inputs;
	}

	bool FEvalNodeWeightedSum::Evaluate(double &OutValue) const
	{
		bool bInputEvaluated = false;
		OutValue = 0;

		for (const auto& WeightedInput : WeightedLinkedInputs)
		{
			double InputValue = 0.0f;
			
			if (WeightedInput.Key->TryGetValue(InputValue))
			{
				bInputEvaluated = true;
			}
			OutValue += WeightedInput.Key->GetValue() * WeightedInput.Value;
		}
		
		if (Range.HasLowerBound() && OutValue < Range.GetLowerBoundValue())
		{
			OutValue = Range.GetLowerBoundValue();
		}
		if (Range.HasUpperBound() && OutValue > Range.GetUpperBoundValue())
		{
			OutValue = Range.GetUpperBoundValue();
		}
		
		return bInputEvaluated;
	}

	void FEvalNodeWeightedSum::Initialize(const TMap<FString, EvalPtr>& Nodes)
	{
		FEvalNode::Initialize(Nodes);
		WeightedLinkedInputs.Empty(WeightedLinkedInputNames.Num());

		for (const TPair<FString, double>& Pair : WeightedLinkedInputNames)
		{
			if (const EvalPtr* Node = Nodes.Find(Pair.Key))
			{
				if (Node->IsValid())
				{
					WeightedLinkedInputs.Add(*Node, Pair.Value);
				}
			}
			// todo: log error?
		}

		// Will be considered not initialized if any node could not be found
		bInitialized = WeightedLinkedInputs.Num() == WeightedLinkedInputNames.Num();
	}

	FEvalNodePiecewiseLinear::FEvalNodePiecewiseLinear(const FRigMapperSdkFeature& FeatureDefinition):
		FEvalNode(FeatureDefinition.Name)
	{
		LinkedInputName = FeatureDefinition.Input;

		for (const FRigMapperSdkKey& Key : FeatureDefinition.Keys)
		{
			Keys.Add({ Key.In, Key.Out });
		}
		Keys.Sort([](const TPair<double,double>& Key1, const TPair<double,double>& Key2) { return Key1.Key < Key2.Key; });
	}

	bool FEvalNodePiecewiseLinear::Evaluate(double &OutValue) const
	{
		double InputValue = 0.0f;

		if (!LinkedInput->TryGetValue(InputValue))
		{
			return false;
		}

		if (!Evaluate_Static(InputValue, Keys, OutValue))
		{
			UE_LOG(LogRigMapper, Warning, TEXT("PiecewiseLinear could not calculate the output value"))
			return false;	
		}

		return true;
	}

	bool FEvalNodePiecewiseLinear::Evaluate_Static(const double InputValue, const TArray<TPair<double,double>>& Keys, double &OutValue)
	{
		if (InputValue <= Keys[0].Key)
		{
			OutValue = Keys[0].Value;
			return true;
		}
	
		if (InputValue >= Keys.Last().Key)
		{
			OutValue = Keys.Last().Value;
			return true;
		}
	
		for (int32 KeyIndex = 1 ; KeyIndex < Keys.Num(); KeyIndex++)
		{
			const TPair<double, double>& CurrentKey = Keys[KeyIndex];
			
			if (InputValue == CurrentKey.Key)
			{
				OutValue = CurrentKey.Value;
				return true;
			}
			if (InputValue < CurrentKey.Key)
			{
				const TPair<double, double>& PrevKey = Keys[KeyIndex - 1];
				
				const double Percent = (InputValue - PrevKey.Key) / (CurrentKey.Key - PrevKey.Key);

				OutValue = PrevKey.Value + Percent * (CurrentKey.Value - PrevKey.Value);
				return true;
			}
		}

		return false;
	}

	void FEvalNodePiecewiseLinear::Initialize(const TMap<FString, EvalPtr>& Nodes)
	{
		FEvalNode::Initialize(Nodes);
		LinkedInput.Reset();
		
		if (const EvalPtr* Node = Nodes.Find(LinkedInputName))
		{
			LinkedInput = *Node;
		}

		bInitialized = LinkedInput.IsValid();
	}

	FEvalNodeMultiply::FEvalNodeMultiply(const FRigMapperMultiplyFeature& FeatureDefinition):
		FEvalNode(FeatureDefinition.Name), LinkedInputNames(FeatureDefinition.Inputs)
	{
	}

	bool FEvalNodeMultiply::Evaluate(double &OutValue) const
	{
		if (LinkedInputs.IsEmpty())
		{
			return false;
		}

		OutValue = 1.0;
		bool bInputEvaluated = false;

		for (const EvalPtr& Input : LinkedInputs)
		{
			double InputValue = 0.0f;

			if (Input->TryGetValue(InputValue))
			{
				bInputEvaluated = true;
			}
			OutValue *= Input->GetValue();
		}

		return bInputEvaluated;
	}

	void FEvalNodeMultiply::Initialize(const TMap<FString, EvalPtr>& Nodes)
	{
		FEvalNode::Initialize(Nodes);
		LinkedInputs.Empty(LinkedInputNames.Num());

		for (const FString& InputName : LinkedInputNames)
		{
			if (const EvalPtr* Node = Nodes.Find(InputName))
			{
				if (Node->IsValid())
				{
					LinkedInputs.Add(*Node);
				}
			}
			// todo: log error?
		}

		// Will be considered not initialized if any node could not be found
		bInitialized = LinkedInputs.Num() == LinkedInputNames.Num();
	}
}