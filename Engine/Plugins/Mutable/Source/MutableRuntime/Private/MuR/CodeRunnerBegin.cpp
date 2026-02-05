// Copyright Epic Games, Inc. All Rights Reserved.

#include "MuR/CodeRunnerBegin.h"

#include "CodeRunner.h"
#include "MuR/MutableTrace.h"
#include "MuR/Model.h"
#include "MuR/Operations.h"
#include "MuR/System.h"
#include "MuR/External/Operation.h"


namespace UE::Mutable::Private
{
	CodeRunnerBegin::CodeRunnerBegin(
			const TSharedRef<FLiveInstance>& InLiveInstance,
			uint32 InLodMask) :
		Model(InLiveInstance->Model),
		Params(InLiveInstance->Parameters),
		Program(InLiveInstance->Model->GetProgram()),
		LodMask(InLodMask),
		Executed(InLiveInstance->Model->GetProgram().OpAddress.Num()),
		ProgramCache(InLiveInstance->Cache),
		MeshIdRegistry(InLiveInstance->MeshIdRegistry),
		ImageIdRegistry(InLiveInstance->ImageIdRegistry),
		MaterialIdRegistry(InLiveInstance->MaterialIdRegistry),
		SkeletalMeshIdRegistry(InLiveInstance->SkeletalMeshIdRegistry),
		PassthroughObjectLoader(InLiveInstance->PassthroughObjectLoader)
	{
	}

	
	bool FScheduledOpInline::operator==(const FScheduledOpInline& Other) const
	{
		return At == Other.At && Stage == Other.Stage && ExecutionIndex == Other.ExecutionIndex;
	}


	uint32 GetTypeHash(const FScheduledOpInline& Op)
	{
		uint32 Hash = Op.At;
		
		Hash = HashCombineFast(Hash, Op.Stage);
		Hash = HashCombineFast(Hash, Op.ExecutionIndex);

		return Hash;
	}


	uint32 GetTypeHash(const FCacheAddressInline& Address)
	{
		return HashCombineFast(Address.At, static_cast<uint32>(Address.ExecutionIndex));
	}


	FOpSet::FOpSet(int32 NumElements)
	{
		Index0.SetNum(NumElements, false);
	}


	bool FOpSet::Contains(const FCacheAddressInline& Item)
	{
		if (Item.ExecutionIndex == 0)
		{
			return Index0[Item.At];
		}
		else
		{
			return IndexOther.Contains(Item);
		}
	}


	void FOpSet::Add(const FCacheAddressInline& Item)
	{
		if (Item.ExecutionIndex == 0)
		{
			Index0[Item.At] = true;
		}
		else
		{
			IndexOther.Add(Item);
		}
	}
	
	
	FStackValue FStack::Pop()
	{
		return TArray::Pop(EAllowShrinking::No);
	}
	

	FScheduledOpInline CodeRunnerBegin::PopOp()
	{
		return Items.Pop(EAllowShrinking::No);
	}


	void CodeRunnerBegin::PushOp(const FScheduledOpInline& Item)
	{
		check(Item.At < static_cast<uint32>(Program.OpAddress.Num()));

		if (!Item.At)
		{
			return;
		}

		Items.Push(Item);
	}
 

	void CodeRunnerBegin::StoreInt(const FCacheAddressInline& To, int32 Value)
	{
		if (!To.At)
		{
			return;
		}
		
		Executed.Add(To);

		FStackValue StackValue;
		StackValue.Set<int32>(Value);
		Stack.Push(StackValue);

		ResultsInt.Add(To, Value);
	}


	void CodeRunnerBegin::StoreFloat(const FCacheAddressInline& To, float Value)
	{
		if (!To.At)
		{
			return;
		}
		
		Executed.Add(To);

		FStackValue StackValue;
		StackValue.Set<float>(Value);
		Stack.Push(StackValue);

		ResultsFloat.Add(To, Value);
	}


	void CodeRunnerBegin::StoreBool(const FCacheAddressInline& To, bool Value)
	{
		if (!To.At)
		{
			return;
		}
		
		Executed.Add(To);

		FStackValue StackValue;
		StackValue.Set<bool>(Value);
		Stack.Push(StackValue);
			
		ResultsBool.Add(To, Value);
	}


	void CodeRunnerBegin::StoreInstance(const FCacheAddressInline& To, const TManagedPtr<const FInstance>& Value)
	{
		if (!To.At)
		{
			return;
		}

		Executed.Add(To);

		FStackValue StackValue;
		StackValue.Set<TManagedPtr<const FInstance>>(Value);
		Stack.Push(StackValue);

		ResultsInstance.Add(To, Value);
	}


	void CodeRunnerBegin::StoreString(const FCacheAddressInline& To, const TManagedPtr<const String>& Value)
	{
		if (!To.At)
		{
			return;
		}
		
		Executed.Add(To);

		FStackValue StackValue;
		StackValue.Set<TManagedPtr<const String>>(Value);
		Stack.Push(StackValue);

		ResultsString.Add(To, Value);
	}


	void CodeRunnerBegin::StoreExtensionData(const FCacheAddressInline& To, const TManagedPtr<const FExtensionData>& Value)
	{
		if (!To.At)
		{
			return;
		}
		
		Executed.Add(To);

		FStackValue StackValue;
		StackValue.Set<TManagedPtr<const FExtensionData>>(Value);
		Stack.Push(StackValue);

		ResultsExtensionData.Add(To, Value);
	}


	void CodeRunnerBegin::StoreNone(const FCacheAddressInline& To)
	{
		if (!To.At)
		{
			return;
		}
		
		Executed.Add(To);
	}


	void CodeRunnerBegin::StoreMaterial(const FCacheAddressInline& To, const TManagedPtr<const FMaterial>& Value)
	{
		if (!To.At)
		{
			return;
		}
		
		Executed.Add(To);

		FStackValue StackValue;
		StackValue.Set<TManagedPtr<const FMaterial>>(Value);
		Stack.Push(StackValue);

		ResultsMaterial.Add(To, Value);
	}


	int32 CodeRunnerBegin::LoadInt(const FCacheAddressInline& To)
	{
		if (!To.At)
		{
			return 0;	
		}
		
		return Stack.Pop().Get<int32>();
	}


	float CodeRunnerBegin::LoadFloat(const FCacheAddressInline& To)
	{
		if (!To.At)
		{
			return 0.0f;	
		}

		return Stack.Pop().Get<float>();
	}


	bool CodeRunnerBegin::LoadBool(const FCacheAddressInline& To)
	{
		if (!To.At)
		{
			return false;	
		}

		return Stack.Pop().Get<bool>();
	}


	TManagedPtr<const FInstance> CodeRunnerBegin::LoadInstance(const FCacheAddressInline& To)
	{
		if (!To.At)
		{
			return nullptr;	
		}
			
		return Stack.Pop().Get<TManagedPtr<const FInstance>>();
	}


	TManagedPtr<const String> CodeRunnerBegin::LoadString(const FCacheAddressInline& To)
	{
		if (!To.At)
		{
			return nullptr;	
		}
		
		return Stack.Pop().Get<TManagedPtr<const String>>();
	}


	TManagedPtr<const FExtensionData> CodeRunnerBegin::LoadExtensionData(const FCacheAddressInline& To)
	{
		if (!To.At)
		{
			return nullptr;	
		}
		
		return Stack.Pop().Get<TManagedPtr<const FExtensionData>>();
	}


	TManagedPtr<const FMaterial> CodeRunnerBegin::LoadMaterial(const FCacheAddressInline& To)
	{
		if (!To.At)
		{
			return nullptr;	
		}
		
		return Stack.Pop().Get<TManagedPtr<const FMaterial>>();
	}


	TManagedPtr<const FInstance> CodeRunnerBegin::RunCode(const FScheduledOpInline& Root)
	{
		MUTABLE_CPUPROFILER_SCOPE(CodeRunnerBegin::RunCode);
		
		PushOp(Root);
		
		while (!Items.IsEmpty())
		{
			const FScheduledOpInline Item = PopOp();
			
			const EOpType Type = Program.GetOpType(Item.At);

			if (Executed.Contains(Item))
			{
				bool bExecute = false;
				
				switch (GetOpDataType(Type))
				{
				case EDataType::Bool:
					{
						if (Item.bEvaluate)
						{
							if (bool* Result = ResultsBool.Find(Item))
							{
								FStackValue Value;
								Value.Set<bool>(*Result);
					
								Stack.Push(Value);
							}
							else
							{
								bExecute = true;
							}
						}
						
						break;
					}

				case EDataType::Int:
					{
						if (Item.bEvaluate)
						{
							if (int32* Result = ResultsInt.Find(Item))
							{
								FStackValue Value;
								Value.Set<int32>(*Result);
					
								Stack.Push(Value);
							}
							else
							{
								bExecute = true;
							}
						}
						
						break;
					}
					
				case EDataType::Instance:
					{
						if (Item.bEvaluate)
						{
							if (TManagedPtr<const FInstance>* Result = ResultsInstance.Find(Item))
							{
								FStackValue Value;
								Value.Set<TManagedPtr<const FInstance>>(*Result);
					
								Stack.Push(Value);
							}
							else
							{
								bExecute = true;
							}
						}
						
						break;
					}
					
				case EDataType::String:
					{
						if (Item.bEvaluate)
						{
							if (TManagedPtr<const String>* Result = ResultsString.Find(Item))
							{
								FStackValue Value;
								Value.Set<TManagedPtr<const String>>(*Result);
					
								Stack.Push(Value);
							}
							else
							{
								bExecute = true;
							}
						}
						
						break;
					}
								
				case EDataType::ExtensionData:
					{
						if (Item.bEvaluate)
						{
							if (TManagedPtr<const FExtensionData>* Result = ResultsExtensionData.Find(Item))
							{
								FStackValue Value;
								Value.Set<TManagedPtr<const FExtensionData>>(*Result);
					
								Stack.Push(Value);
							}
							else
							{
								bExecute = true;
							}
						}

						break;
					}

				case EDataType::Scalar:
					{
						if (Item.bEvaluate)
						{
							if (float* Result = ResultsFloat.Find(Item))
							{
								FStackValue Value;
								Value.Set<float>(*Result);
					
								Stack.Push(Value);
							}
							else
							{
								bExecute = true;
							}
						}
						
						break;
					}
				case EDataType::Material:
					{
						FStackValue Value;
						Value.Set<TManagedPtr<const FMaterial>>(ResultsMaterial[Item]);

						Stack.Push(Value);
						break;
					}
					
				case EDataType::Color:		
				case EDataType::Projector:	
				case EDataType::Mesh:		
				case EDataType::Image:		
				case EDataType::Layout:		
				case EDataType::InstancedStruct:		
				case EDataType::SkeletalMesh:		
					break;

				default:
					unimplemented();
				}
				
				if (!bExecute)
				{
					continue;
				}
			}
			
			switch (Type)
			{
			case EOpType::CO_CONSTANT:
			case EOpType::IM_CONSTANT:
			case EOpType::LA_CONSTANT:
			case EOpType::MA_CONSTANT:
			case EOpType::PR_CONSTANT:
			case EOpType::CO_PARAMETER:
			case EOpType::MA_PARAMETER:
			case EOpType::PR_PARAMETER:
			case EOpType::SK_PARAMETER:
			case EOpType::IM_PARAMETER:
			case EOpType::IM_PARAMETER_FROM_MATERIAL:
			case EOpType::IS_PARAMETER:
				{
					check(!Item.bEvaluate);

					StoreNone(Item);
					break;
				}

			case EOpType::MI_PARAMETER:
				{
					StoreMaterial(Item,MakeManaged<const FMaterial>());
					break;
				}
			
			case EOpType::IN_CONDITIONAL:
				check(Item.bEvaluate);

			case EOpType::CO_CONDITIONAL:
			case EOpType::ED_CONDITIONAL:
			case EOpType::IM_CONDITIONAL:
			case EOpType::LA_CONDITIONAL:
			case EOpType::ME_CONDITIONAL:
			case EOpType::SC_CONDITIONAL:
			case EOpType::MI_CONDITIONAL:
			case EOpType::NU_CONDITIONAL:
				{
					OP::ConditionalArgs Args = Program.GetOpArgs<OP::ConditionalArgs>(Item.At);

					switch(Item.Stage)
					{
					case 0:
						{
							PushOp(FScheduledOpInline(Item,1));
							PushOp(FScheduledOpInline(Args.condition, Item, true));

							break;
						}

					case 1:
						{
							const bool Value = LoadBool(Args.condition);

							OP::ADDRESS ResultAt = Value ? Args.yes : Args.no;

							// Schedule the end of this instruction if necessary
							FScheduledOpInline NextStage(Item, 2);
							NextStage.CustomState = ResultAt;
							PushOp(NextStage);
							
							PushOp(FScheduledOpInline(ResultAt, Item));
							
							break;
						}

					case 2:
						{
							if (Item.bEvaluate)
							{
								switch (GetOpDataType(Type))
								{
								case EDataType::Int:
									StoreInt(Item, LoadInt(Item.CustomState));
									break;
							
								case EDataType::String:
									StoreString(Item, LoadString(Item.CustomState));
									break;

								case EDataType::Instance:
									StoreInstance(Item, LoadInstance(Item.CustomState));
									break;

								case EDataType::ExtensionData:
									StoreExtensionData(Item, LoadExtensionData(Item.CustomState));
									break;
							
								case EDataType::Scalar:		
									StoreFloat(Item, LoadFloat(Item.CustomState));
									break;
							
								case EDataType::Material:
									StoreMaterial(Item, LoadMaterial(Item.CustomState));
									break;

								case EDataType::Color:		
								case EDataType::Projector:	
								case EDataType::Mesh:		
								case EDataType::Image:		
								case EDataType::Layout:		
									StoreNone(Item);
									break;

								case EDataType::Bool:
									check(false);
								
								default:
									unimplemented();
								}
							}
							else
							{
								StoreNone(Item);
							}
							
							break;
						}

					default:
						unimplemented();
					}
				
					break;
				}
			
			case EOpType::CO_SWITCH:
			case EOpType::ED_SWITCH:
			case EOpType::IM_SWITCH:
			case EOpType::IN_SWITCH:
			case EOpType::LA_SWITCH:
			case EOpType::ME_SWITCH:
			case EOpType::NU_SWITCH:
			case EOpType::SC_SWITCH:
			case EOpType::MI_SWITCH:
				{
					const uint8* Data = Program.GetOpArgsPointer(Item.At);

					OP::ADDRESS VarAddress;
					FMemory::Memcpy(&VarAddress, Data, sizeof(OP::ADDRESS));
					Data += sizeof(OP::ADDRESS);

					OP::ADDRESS DefAddress;
					FMemory::Memcpy(&DefAddress, Data, sizeof(OP::ADDRESS));
					Data += sizeof(OP::ADDRESS);

					OP::FSwitchCaseDescriptor CaseDesc;
					FMemory::Memcpy(&CaseDesc, Data, sizeof(OP::FSwitchCaseDescriptor));
					Data += sizeof(OP::FSwitchCaseDescriptor);

					switch (Item.Stage)
					{
					case 0:
						{
							if (VarAddress)
							{
								PushOp(FScheduledOpInline(Item, 1));
								PushOp(FScheduledOpInline(VarAddress, Item, true));
							}
							else
							{
								if (Item.bEvaluate)
								{
									switch (GetOpDataType(Type))
									{
									case EDataType::Bool:
										StoreBool(Item, false);
										break;
								
									case EDataType::Int:
										StoreInt(Item, 0);
										break;
								
									case EDataType::Instance:
										StoreInstance(Item, nullptr);
										break;

									case EDataType::String:
										StoreString(Item, nullptr);
										break;
								
									case EDataType::ExtensionData:
										StoreExtensionData(Item, MakeManaged<FExtensionData>());
										break;

									case EDataType::Scalar:
										StoreFloat(Item, 0.0f);
										break;

									case EDataType::Material:
										StoreMaterial(Item, MakeManaged<const FMaterial>());
										break;
									
									case EDataType::Color:			
									case EDataType::Projector:		
									case EDataType::Mesh:			
									case EDataType::Image:			
									case EDataType::Layout:			
										StoreNone(Item);
										break;
								
									default:
										unimplemented()
									}
								}
								else
								{
									StoreNone(Item);
								}
							}
							break;
						}

					case 1:
						{
							// Get the variable result
							int32 Var = LoadInt(VarAddress);

							OP::ADDRESS ValueAt = DefAddress;

							if (!CaseDesc.bUseRanges)
							{
								for (uint32 C = 0; C < CaseDesc.Count; ++C)
								{
									int32 Condition;
									FMemory::Memcpy(&Condition, Data, sizeof(int32));
									Data += sizeof(int32);

									OP::ADDRESS CaseAt;
									FMemory::Memcpy(&CaseAt, Data, sizeof(OP::ADDRESS));
									Data += sizeof(OP::ADDRESS);

									if (CaseAt && Var == (int32)Condition)
									{
										ValueAt = CaseAt;
										break;
									}
								}
							}
							else
							{
								for (uint32 C = 0; C < CaseDesc.Count; ++C)
								{
									int32 ConditionStart;
									FMemory::Memcpy(&ConditionStart, Data, sizeof(int32));
									Data += sizeof(int32);

									uint32 RangeSize;
									FMemory::Memcpy(&RangeSize, Data, sizeof(uint32));
									Data += sizeof(uint32);

									OP::ADDRESS CaseAt;
									FMemory::Memcpy(&CaseAt, Data, sizeof(OP::ADDRESS));
									Data += sizeof(OP::ADDRESS);

									if (CaseAt && Var >= ConditionStart && Var < int32(ConditionStart + RangeSize))
									{
										ValueAt = CaseAt;
										break;
									}
								}
							}

							// Schedule the end of this instruction if necessary
							FScheduledOpInline NextStage(Item, 2);
							NextStage.CustomState = ValueAt;
							PushOp(NextStage);

							PushOp(FScheduledOpInline(ValueAt, Item));
							
							break;
						}
						
					case 2:
						{
							if (Item.bEvaluate)
							{
								switch (GetOpDataType(Type))
								{
								case EDataType::Bool:
									StoreBool(Item, LoadBool(Item.CustomState));
									break;

								case EDataType::Int:
									StoreInt(Item, LoadInt(Item.CustomState));
									break;

								case EDataType::Instance:
									StoreInstance(Item, LoadInstance(Item.CustomState));
									break;
								
								case EDataType::String:
									StoreString(Item, LoadString(Item.CustomState));
									break;
								
								case EDataType::ExtensionData:
									StoreExtensionData(Item, LoadExtensionData(Item.CustomState));
									break;

								case EDataType::Scalar:
									StoreFloat(Item, LoadFloat(Item.CustomState));
									break;

								case EDataType::Material:
									StoreMaterial(Item, LoadMaterial(Item.CustomState));
									break;

								case EDataType::Color:
								case EDataType::Projector:
								case EDataType::Mesh:
								case EDataType::Image:
								case EDataType::Layout:
									StoreNone(Item);
									break;

								default:
									unimplemented();
								}
							}
							else
							{
							}

							break;
						}

					default:
						unimplemented();
					}

					break;
				}

			case EOpType::IN_ADDMESH:
				{
					check(Item.bEvaluate);

					OP::InstanceAddArgs Args = Program.GetOpArgs<OP::InstanceAddArgs>(Item.At);
					switch (Item.Stage)
					{
					case 0:
						{
							PushOp(FScheduledOpInline(Item, 1));
							PushOp(FScheduledOpInline(Args.instance, Item));
							PushOp(FScheduledOpInline(Args.value, Item, false));
							
							break;
						}

					case 1:
						{
							TManagedPtr<const FInstance> InInstance;
							if (Args.instance)
							{
								InInstance = LoadInstance(Args.instance);
							}

							TManagedPtr<FInstance> Instance;
							if (InInstance)
							{
								Instance = UE::Mutable::Private::CloneOrTakeOver<FInstance>(MoveTemp(InInstance));
							}
							else
							{
								Instance = MakeManaged<FInstance>();
							}
							
							if (Args.value)
							{
								FMeshId MeshId = FSystem::GetMeshId(MeshIdRegistry, *Model.Get(), *Params.Get(), Args.value);
								OP::ADDRESS NameAd = Args.name;
								check(NameAd < (uint32)Program.ConstantStrings.Num());
								const FString& Name = Program.ConstantStrings[NameAd];
								Instance->SetMesh(0, 0, MeshId, FName(Name));
							}
							
							StoreInstance(Item, Instance);
							break;
						}

					default:
						unimplemented();
					}
					
					break;
				}

			case EOpType::IN_ADDMATERIAL:
				{
					check(Item.bEvaluate);

					OP::InstanceAddMaterialArgs Args = Program.GetOpArgs<OP::InstanceAddMaterialArgs>(Item.At);
					switch (Item.Stage)
					{
					case 0:
						{
							PushOp(FScheduledOpInline(Item, 1));
							PushOp(FScheduledOpInline(Args.Instance, Item));
							PushOp(FScheduledOpInline(Args.Material, Item, false));
							
							break;
						}

					case 1:
						{
							TManagedPtr<const FInstance> InInstance;
							if (Args.Instance)
							{
								InInstance = LoadInstance(Args.Instance);
							}

							TManagedPtr<FInstance> Instance;
							if (InInstance)
							{
								Instance = UE::Mutable::Private::CloneOrTakeOver<FInstance>(MoveTemp(InInstance));
							}
							else
							{
								Instance = MakeManaged<FInstance>();
							}


							if (Args.Material)
							{
        						FMaterialId MaterialId = FSystem::GetMaterialId(MaterialIdRegistry, *Model.Get(), *Params.Get(), Args.Material);
								Instance->SetMaterialId(0, 0, 0, MaterialId);

								LoadMaterial(Args.Material);
							}
							
							StoreInstance( Item, Instance);
							break;
						}

					default:
						unimplemented();
					}

					break;
				}
					
			case EOpType::IN_ADDOVERLAYMATERIAL:
				{
					check(Item.bEvaluate);

					OP::InstanceAddOverlayMaterialArgs Args = Program.GetOpArgs<OP::InstanceAddOverlayMaterialArgs>(Item.At);
					switch (Item.Stage)
					{
					case 0:
						{
							PushOp(FScheduledOpInline(Item, 1));
							PushOp(FScheduledOpInline(Args.Instance, Item));
							PushOp(FScheduledOpInline(Args.Material, Item, false));

							break;
						}

					case 1:
						{
							TManagedPtr<const FInstance> InInstance;
							if (Args.Instance)
							{
								InInstance = LoadInstance(Args.Instance);
							}

							TManagedPtr<FInstance> Instance;
							if (InInstance)
							{
								Instance = UE::Mutable::Private::CloneOrTakeOver<FInstance>(MoveTemp(InInstance));
							}
							else
							{
								Instance = MakeManaged<FInstance>();
							}

							if (Args.Material)
							{
								const FMaterialId MaterialId = FSystem::GetMaterialId(MaterialIdRegistry,  *Model.Get(),  *Params.Get(), Args.Material);
        					
								const FName& SlotName = Args.SlotName == INDEX_NONE ? FName() : FName(Program.ConstantStrings[Args.SlotName]);
								if (SlotName.IsNone())
								{
									Instance->SetOverlayMaterialId(0, MaterialId);
								}
								else
								{
									Instance->AddOverlayMaterial(0, SlotName, MaterialId);
								}
								
								// Pop Material
								LoadMaterial(Args.Material);
							}
							
							StoreInstance( Item, Instance);
							break;
						}

					default:
						unimplemented();
					}

					break;
				}

			case EOpType::IN_ADDOVERRIDEMATERIAL:
				{
					OP::InstanceAddOverrideMaterialArgs Args = Program.GetOpArgs<OP::InstanceAddOverrideMaterialArgs>(Item.At);
					switch (Item.Stage)
					{
					case 0:
						{
							PushOp(FScheduledOpInline(Item, 1));
							PushOp(FScheduledOpInline(Args.Instance, Item));
							PushOp(FScheduledOpInline(Args.Material, Item, false));

							break;
						}

					case 1:
						{
							TManagedPtr<const FInstance> InInstance;
							if (Args.Instance)
							{
								InInstance = LoadInstance(Args.Instance);
							}

							TManagedPtr<FInstance> Instance;
							if (InInstance)
							{
								Instance = UE::Mutable::Private::CloneOrTakeOver<FInstance>(MoveTemp(InInstance));
							}
							else
							{
								Instance = MakeManaged<FInstance>();
							}

							if (Args.Material)
							{
								FMaterialId MaterialId = FSystem::GetMaterialId(MaterialIdRegistry, *Model.Get(), *Params.Get(), Args.Material);
								const FString& SlotName = Program.ConstantStrings[Args.SlotName];
								Instance->AddOverrideMaterial(0, FName(SlotName), MaterialId);

								// Pop Material
								LoadMaterial(Args.Material);
							}
							
							StoreInstance( Item, Instance);
							break;
						}

					default:
						unimplemented();
					}

					break;
				}
				
			case EOpType::IN_ADDCOMPONENT:
				{
					check(Item.bEvaluate);

					OP::InstanceAddComponentArgs Args = Program.GetOpArgs<OP::InstanceAddComponentArgs>(Item.At);
					switch (Item.Stage)
					{
					case 0:
						{
							PushOp(FScheduledOpInline(Item, 1));
							PushOp(FScheduledOpInline(Args.Instance, Item));
							PushOp(FScheduledOpInline(Args.Value, Item));
							
							break;
						}

					case 1:
						{
							TManagedPtr<const FInstance> InInstance;
							if (Args.Instance)
							{
								InInstance = LoadInstance(Args.Instance);
							}

							TManagedPtr<FInstance> Instance;
							if (InInstance)
							{
								Instance = UE::Mutable::Private::CloneOrTakeOver<FInstance>(MoveTemp(InInstance));
							}
							else
							{
								Instance = MakeManaged<FInstance>();
							}

							if (Args.Value)
							{
								TManagedPtr<const FInstance> pComp = LoadInstance(Args.Value);

								int32 NewComponentIndex = Instance->AddComponent();

								if ( !pComp->Components.IsEmpty() )
								{
									Instance->Components[NewComponentIndex] = pComp->Components[0];

									// Id
									Instance->Components[NewComponentIndex].Id = Args.ExternalId;
								}
							}

							StoreInstance(Item, Instance);
							break;
						}

					default:
						unimplemented();
					}

					break;
				}
				
			case EOpType::IN_ADDSTRING:
				{
					check(Item.bEvaluate);

					OP::InstanceAddArgs Args = Program.GetOpArgs<OP::InstanceAddArgs>( Item.At );
					switch (Item.Stage)
					{
					case 0:
						{
							PushOp(FScheduledOpInline(Item, 1));
							PushOp(FScheduledOpInline(Args.instance, Item));
							PushOp(FScheduledOpInline(Args.value, Item, false));

							break;
						}

					case 1:
						{
							TManagedPtr<const FInstance> InInstance;
							if (Args.instance)
							{
								InInstance = LoadInstance(Args.instance);
							}

							TManagedPtr<FInstance> Instance;
							if (InInstance)
							{
								Instance = UE::Mutable::Private::CloneOrTakeOver<FInstance>(MoveTemp(InInstance));
							}
							else
							{
								Instance = MakeManaged<FInstance>();
							}
							
							StoreInstance( Item, Instance );
							break;
						}

					default:
						unimplemented();
					}

					break;
				}
				
			case EOpType::IN_ADDSURFACE:
				{
					check(Item.bEvaluate);

					OP::InstanceAddArgs Args = Program.GetOpArgs<OP::InstanceAddArgs>(Item.At);
		            switch (Item.Stage)
		            {
		            case 0:
			            {
		            		PushOp(FScheduledOpInline(Item, 1));
				            PushOp(FScheduledOpInline(Args.instance, Item));
				            PushOp(FScheduledOpInline(Args.value, Item));

				            break;
			            }
		            
		            case 1:
		            {
		            	TManagedPtr<const FInstance> InInstance;
		            	if (Args.instance)
		            	{
		            		InInstance = LoadInstance(Args.instance);
		            	}

		            	TManagedPtr<FInstance> Instance;
		            	if (InInstance)
		            	{
		            		Instance = UE::Mutable::Private::CloneOrTakeOver<FInstance>(MoveTemp(InInstance));
		            	}
		            	else
		            	{
		            		Instance = MakeManaged<FInstance>();
		            	}

		                // Empty surfaces are ok, they still need to be created, because they may contain
		                // additional information like internal or external IDs
		            	TManagedPtr<const FInstance> Value;
		            	if (Args.value)
		            	{
		            		Value = LoadInstance(Args.value);
		            	}
		            		
	                    int32 SurfaceIndex = Instance->AddSurface(0, 0);

	                    // Surface data
	                    if (Value &&
	                        Value->Components.Num() &&
							Value->Components[0].LODs.Num() &&
	                        Value->Components[0].LODs[0].Surfaces.Num())
	                    {
	                        Instance->Components[0].LODs[0].Surfaces[SurfaceIndex] = Value->Components[0].LODs[0].Surfaces[0];
	                    }

	                    // Name
	                    OP::ADDRESS nameAd = Args.name;
	                    check( nameAd < (uint32)Program.ConstantStrings.Num() );
	                    const FString& Name = Program.ConstantStrings[ nameAd ];
	                    Instance->SetSurfaceName( 0, 0, SurfaceIndex, FName(Name) );

	                    // IDs
	                    Instance->Components[0].LODs[0].Surfaces[SurfaceIndex].InternalId = Args.id;
	                    Instance->Components[0].LODs[0].Surfaces[SurfaceIndex].ExternalId = Args.ExternalId;
		            		
		                StoreInstance(Item, Instance);
		                break;
		            }

		            default:
		                check(false);
		            }

		            break;
				}

			case EOpType::IN_ADDLOD:
				{
					check(Item.bEvaluate);

					const uint8* Data = Program.GetOpArgsPointer(Item.At);

					uint8 LODCount;
					FMemory::Memcpy(&LODCount, Data, sizeof(uint8));
					Data += sizeof(uint8);

					switch (Item.Stage)
		            {
		            case 0:
		            {
		            	PushOp(FScheduledOpInline( Item, 1));

		                for (uint8 LODIndex = 0; LODIndex < LODCount; ++LODIndex)
		                {
							OP::ADDRESS LODAddress;
							FMemory::Memcpy(&LODAddress, Data, sizeof(OP::ADDRESS));
							Data += sizeof(OP::ADDRESS);

		                    if (LODAddress)
		                    {
		                        const bool bSelectedLod = ((1 << LODIndex) & LodMask) != 0;
		                        if (bSelectedLod)
		                        {
		                        	PushOp(FScheduledOpInline(LODAddress, Item));
		                        }
		                    }
		                }


		                break;
		            }

		            case 1:
		            {
		                // Assemble result
						TManagedPtr<FInstance> Result = MakeManaged<FInstance>();
						int32 ComponentIndex = Result->AddComponent();

		                for (uint8 LODIndex = 0; LODIndex < LODCount; ++LODIndex)
		                {
							OP::ADDRESS LODAddress;
							FMemory::Memcpy(&LODAddress, Data, sizeof(OP::ADDRESS));
							Data += sizeof(OP::ADDRESS);
							
							if (LODAddress)
		                    {						
								bool bIsSelectedLod = ((1 << LODIndex) & LodMask ) != 0;

								// Add an empty LOD even if not selected.
								int32 InstanceLODIndex = Result->AddLOD(ComponentIndex);
								
								if (bIsSelectedLod)
		                        {
									TManagedPtr<const FInstance> LOD = LoadInstance(LODAddress);

		                            // In a degenerated case, the returned pLOD may not have an LOD inside
 									if (!LOD->Components.IsEmpty() &&
										!LOD->Components[0].LODs.IsEmpty())
									{
										Result->Components[ComponentIndex].LODs[InstanceLODIndex] = LOD->Components[0].LODs[0];
									}
								}
		                    }
		                }

		                StoreInstance(Item, Result);
		                break;
		            }

		            default:
		                unimplemented();
		            }

		            break;
		        }
				
			case EOpType::IN_ADDSKELETALMESH:
				{
					check(Item.bEvaluate);

					OP::InstanceAddArgs Args = Program.GetOpArgs<OP::InstanceAddArgs>(Item.At);
					switch (Item.Stage)
					{
					case 0:
						{
							PushOp(FScheduledOpInline(Item, 1));
							PushOp(FScheduledOpInline(Args.instance, Item));
							PushOp(FScheduledOpInline(Args.value, Item, false));
							
							break;
						}

					case 1:
						{
							TManagedPtr<const FInstance> InInstance;
							if (Args.instance)
							{
								InInstance = LoadInstance(Args.instance);
							}

							TManagedPtr<FInstance> Instance;
							if (InInstance)
							{
								Instance = UE::Mutable::Private::CloneOrTakeOver<FInstance>(MoveTemp(InInstance));
							}
							else
							{
								Instance = MakeManaged<FInstance>();
							}
							
							if (Args.value)
							{
        						FSkeletalMeshId SkeletalMeshId = FSystem::GetSkeletalMeshId(SkeletalMeshIdRegistry, *Model.Get(), *Params.Get(), Args.value);
								Instance->SetSkeletalMeshId(0, SkeletalMeshId);
							}
							
							StoreInstance( Item, Instance);
							break;
						}

					default:
						unimplemented();
					}

					break;
				}
				
			case EOpType::IN_ADDEXTENSIONDATA:
				{
					check(Item.bEvaluate);

					OP::InstanceAddExtensionDataArgs Args = Program.GetOpArgs<OP::InstanceAddExtensionDataArgs>(Item.At);

					switch (Item.Stage)
					{
					case 0:
						{
							PushOp(FScheduledOpInline(Item, 1));
							PushOp(FScheduledOpInline(Args.Instance, Item));
							PushOp(FScheduledOpInline(Args.ExtensionData, Item));

							break;
						}

					case 1:
						{
							TManagedPtr<const FInstance> InInstance;
							if (Args.Instance)
							{
								InInstance = LoadInstance(Args.Instance);
							}

							TManagedPtr<FInstance> Instance;
							if (InInstance)
							{
								Instance = UE::Mutable::Private::CloneOrTakeOver<FInstance>(MoveTemp(InInstance));
							}
							else
							{
								Instance = MakeManaged<FInstance>();
							}
							
							if (TManagedPtr<const FExtensionData> ExtensionData = LoadExtensionData(Args.ExtensionData))
							{
								const OP::ADDRESS NameAddress = Args.ExtensionDataName;
								check(NameAddress < (uint32)Program.ConstantStrings.Num());
								const FString& NameString = Program.ConstantStrings[NameAddress];

								Instance->SetExtensionData(ExtensionData.ToStrongRef(), FName(NameString));
							}

							StoreInstance(Item, Instance);
							break;
						}

					default:
						unimplemented();
					}

					break;
				}
				
			case EOpType::BO_CONSTANT:
				{
					if (Item.bEvaluate)
					{
						OP::BoolConstantArgs Args = Program.GetOpArgs<OP::BoolConstantArgs>(Item.At);

						StoreBool(Item, Args.bValue);
					}
					else
					{
						StoreNone(Item);	
					}
					
					break;
				}

			case EOpType::BO_PARAMETER:
				{
					OP::ParameterArgs Args = Program.GetOpArgs<OP::ParameterArgs>(Item.At);

					if (Item.bEvaluate)
					{
						FScheduledOp Op;
						Op.At = Item.At;
						Op.ExecutionIndex = Item.ExecutionIndex;
        		
						TSharedPtr<FRangeIndex> Index = BuildCurrentOpRangeIndex(Op, *Params, *Model.Get(), *ProgramCache, Args.variable);
						const bool Value = Params->GetBoolValue(Args.variable, Index.Get());
					
						StoreBool(Item, Value);
					}
					else
					{
						StoreNone(Item);	
					}
					
					break;
				}

			case EOpType::BO_AND:
				{
					OP::BoolBinaryArgs Args = Program.GetOpArgs<OP::BoolBinaryArgs>(Item.At);

					if (Item.bEvaluate)
					{
						switch (Item.Stage)
						{
						case 0:
							{
								PushOp(FScheduledOpInline(Item, 1));
								PushOp(FScheduledOpInline(Args.A, Item));
								PushOp(FScheduledOpInline(Args.B, Item));

								break;
							}

						case 1:
							{
								const bool ValueB = LoadBool(Args.A);
								const bool ValueA = LoadBool(Args.B);

								const bool Result = ValueA && ValueB;

								StoreBool(Item, Result);
								break;
							}

						default:
							unimplemented();
						}
					}
					else
					{
						PushOp(FScheduledOpInline(Args.A, Item));
						PushOp(FScheduledOpInline(Args.B, Item));
						StoreNone(Item);	
					}
					
					break;
				}

			case EOpType::BO_OR:
				{
					OP::BoolBinaryArgs Args = Program.GetOpArgs<OP::BoolBinaryArgs>(Item.At);

					if (Item.bEvaluate)
					{
						switch (Item.Stage)
						{
						case 0:
							{
								PushOp(FScheduledOpInline(Item, 1));
								PushOp(FScheduledOpInline(Args.A, Item));
								PushOp(FScheduledOpInline(Args.B, Item));

								break;
							}

						case 1:
							{
								const bool ValueB = LoadBool(Args.A);
								const bool ValueA = LoadBool(Args.B);

								const bool Result = ValueA || ValueB;
							
								StoreBool(Item, Result);
								break;
							}

						default:
							unimplemented();
						}	
					}
					else
					{
						PushOp(FScheduledOpInline(Args.A, Item));
						PushOp(FScheduledOpInline(Args.B, Item));
						StoreNone(Item);	
					}
					
					break;
				}

			case EOpType::BO_NOT:
				{
					OP::BoolNotArgs Args = Program.GetOpArgs<OP::BoolNotArgs>(Item.At);

					if (Item.bEvaluate)
					{
						switch (Item.Stage)
						{
						case 0:
							{
								PushOp(FScheduledOpInline(Item, 1));
								PushOp(FScheduledOpInline(Args.A, Item));

								break;
							}
					
						case 1:
							{
								const bool Value = LoadBool(Args.A);
							
								const bool Result = !Value;
							
								StoreBool(Item, Result);
								break;
							}

						default:
							unimplemented();
						}
					}
					else
					{
						PushOp(FScheduledOpInline(Args.A, Item));
						StoreNone(Item);	
					}
					
					break;
				}

			case EOpType::BO_EQUAL_INT_CONST:
				{
					OP::BoolEqualScalarConstArgs Args = Program.GetOpArgs<OP::BoolEqualScalarConstArgs>(Item.At);

					if (Item.bEvaluate)
					{
						switch (Item.Stage)
						{
						case 0:
							{
								PushOp(FScheduledOpInline(Item, 1));
								PushOp(FScheduledOpInline(Args.Value, Item));

								break;
							}
					
						case 1:
							{
								const int32 Value = LoadInt(Args.Value);
							
								const bool Result = Value == Args.Constant;

								StoreBool(Item, Result);
								break;
							}

						default:
							unimplemented();
						}
					}
					else
					{
						PushOp(FScheduledOpInline(Args.Value, Item));
						StoreNone(Item);	
					}
					
					break;
				}

			case EOpType::SC_CONSTANT:
				{
					if (Item.bEvaluate)
					{
						OP::ScalarConstantArgs Args = Program.GetOpArgs<OP::ScalarConstantArgs>(Item.At);
						
						StoreFloat(Item, Args.Value);
					}
					else
					{
						StoreNone(Item);
					}

					break;
				}
			
				
			case EOpType::SC_PARAMETER:
				{
					OP::ParameterArgs Args = Program.GetOpArgs<OP::ParameterArgs>(Item.At);

					if (Item.bEvaluate)
					{
						FScheduledOp Op;
						Op.At = Item.At;
						Op.ExecutionIndex = Item.ExecutionIndex;
					
						TSharedPtr<FRangeIndex> Index = BuildCurrentOpRangeIndex(Op, *Params, *Model.Get(), *ProgramCache, Args.variable);
						const float Result = Params->GetFloatValue( Args.variable, Index.Get());

						StoreFloat(Item, Result);
					}
					else
					{
						StoreNone(Item);
					}
					
					break;
				}
				
			case EOpType::SC_ARITHMETIC:
				{
					OP::ArithmeticArgs Args = Program.GetOpArgs<OP::ArithmeticArgs>(Item.At);

					if (Item.bEvaluate)
					{
						switch (Item.Stage)
						{
						case 0:
							{
								PushOp(FScheduledOpInline(Item, 1));
								PushOp(FScheduledOpInline(Args.A, Item));
								PushOp(FScheduledOpInline(Args.B, Item));

								break;
							}

						case 1:
							{
								float ValueA = LoadFloat(Args.A);
								float ValueB = LoadFloat(Args.B);

								float Result = 1.0f;
								switch (Args.Operation)
								{
								case OP::ArithmeticArgs::ADD:
									Result = ValueA + ValueB;
									break;

								case OP::ArithmeticArgs::MULTIPLY:
									Result = ValueA * ValueB;
									break;

								case OP::ArithmeticArgs::SUBTRACT:
									Result = ValueA - ValueB;
									break;

								case OP::ArithmeticArgs::DIVIDE:
									Result = ValueA / ValueB;
									break;

								default:
									unimplemented();
								}

								StoreFloat(Item, Result);
								break;
							}

						default:
							unimplemented();
						}
					}
					else
					{
						PushOp(FScheduledOpInline(Args.A, Item));
						PushOp(FScheduledOpInline(Args.B, Item));
						StoreNone(Item);
					}
					
					break;
				}
			
			case EOpType::SC_CURVE:
				{
					OP::ScalarCurveArgs Args = Program.GetOpArgs<OP::ScalarCurveArgs>(Item.At);

					if (Item.bEvaluate)
					{
						switch (Item.Stage)
						{
						case 0:
							{
								PushOp(FScheduledOpInline(Item, 1));
								PushOp(FScheduledOpInline(Args.time, Item));

								break;
							}

						case 1:
							{
								const float Time = LoadFloat(Args.time);

								const FRichCurve& Curve = Program.ConstantCurves[Args.curve];
								float Result = Curve.Eval(Time);

								StoreFloat(Item, Result);
								break;
							}

						default:
							unimplemented();
						}	
					}
					else
					{
						PushOp(FScheduledOpInline(Args.time, Item));
						StoreNone(Item);
					}
					
					break;
				}
				
			case EOpType::ED_CONSTANT:
				{
					check(Item.bEvaluate);

					OP::ResourceConstantArgs Args = Program.GetOpArgs<OP::ResourceConstantArgs>(Item.At);

					// Assume the ROM has been loaded previously
					TManagedPtr<const FExtensionData> SourceConst;
					Program.GetExtensionDataConstant(Args.value, SourceConst);

					check(SourceConst);
					
					StoreExtensionData(Item, SourceConst);
					break;
				}

			case EOpType::ST_CONSTANT:
				{
					if (Item.bEvaluate)
					{
						OP::ResourceConstantArgs Args = Program.GetOpArgs<OP::ResourceConstantArgs>(Item.At);
				
						check(Args.value < static_cast<uint32>(Model->GetProgram().ConstantStrings.Num()));

						const FString& Result = Program.ConstantStrings[Args.value];

						TManagedPtr<const String> Value = MakeManaged<String>(Result);

						StoreString(Item, Value);
					}
					else
					{
						StoreNone(Item);
					}
					
					break;
				}

			case EOpType::ST_PARAMETER:
				{
					OP::ParameterArgs Args = Program.GetOpArgs<OP::ParameterArgs>(Item.At);

					if (Item.bEvaluate)
					{
						FScheduledOp Op;
						Op.At = Item.At;
						Op.ExecutionIndex = Item.ExecutionIndex;
				
						TSharedPtr<FRangeIndex> Index = BuildCurrentOpRangeIndex(Op, *Params, *Model.Get(), *ProgramCache, Args.variable);

						FString Result;
						Params->GetStringValue(Args.variable, Result, Index.Get());

						TManagedPtr<const String> Value = MakeManaged<String>(Result);
					
						StoreString(Item, Value);
					}
					else
					{
						StoreNone(Item);
					}
					
					break;
				}

			case EOpType::NU_CONSTANT:
				{
					if (Item.bEvaluate)
					{
						OP::IntConstantArgs Args = Program.GetOpArgs<OP::IntConstantArgs>(Item.At);

						const int32 Value = Args.Value;
					
						StoreInt(Item, Value);
					}
					else
					{
						StoreNone(Item);
					}
					
					break;
				}

			case EOpType::NU_PARAMETER:
				{
					OP::ParameterArgs Args = Program.GetOpArgs<OP::ParameterArgs>(Item.At);

					if (Item.bEvaluate)
					{
						const int32 Value = Params->GetIntValue(Args.variable);

						StoreInt(Item, Value);
					}
					else
					{
						StoreNone(Item);
					}
					
					break;
				}
			
			case EOpType::CO_ARITHMETIC:
				{
					check(!Item.bEvaluate);

					OP::ArithmeticArgs Args = Program.GetOpArgs<OP::ArithmeticArgs>(Item.At);
					PushOp(FScheduledOpInline(Args.A, Item));
					PushOp(FScheduledOpInline(Args.B, Item));

					StoreNone(Item);
					break;	
				}
	
			case EOpType::CO_FROMSCALARS:
				{
					check(!Item.bEvaluate);

					StoreNone(Item);
					break;
				}
				
			case EOpType::CO_SAMPLEIMAGE:
				{
					check(!Item.bEvaluate);

					OP::ColourSampleImageArgs Args = Program.GetOpArgs<OP::ColourSampleImageArgs>(Item.At);
					PushOp(FScheduledOpInline(Args.Image, Item));

					StoreNone(Item);
					break;
				}
	
			case EOpType::CO_SWIZZLE:
				{
					check(!Item.bEvaluate);

					OP::ColourSwizzleArgs Args = Program.GetOpArgs<OP::ColourSwizzleArgs>(Item.At);
					PushOp(FScheduledOpInline(Args.sources[0], Item));
					PushOp(FScheduledOpInline(Args.sources[1], Item));
					PushOp(FScheduledOpInline(Args.sources[2], Item));
					PushOp(FScheduledOpInline(Args.sources[3], Item));

					StoreNone(Item);
					break;
				}

			case EOpType::ME_CONSTANT:
				{
					check(!Item.bEvaluate);

					OP::MeshConstantArgs Args = Program.GetOpArgs<OP::MeshConstantArgs>(Item.At);
					PassthroughObjectLoader->Add<UMaterialInterface>(Args.ClothID);

					StoreNone(Item);
					break;
				}
			
			case EOpType::ME_APPLYLAYOUT:
				{
					check(!Item.bEvaluate);

					OP::MeshApplyLayoutArgs Args = Program.GetOpArgs<OP::MeshApplyLayoutArgs>(Item.At);
					PushOp(FScheduledOpInline(Args.Mesh, Item));
					//PushOp(FScheduledOpInline(Args.Layout, Item));

					StoreNone(Item);
					break;
				}
	
	
			case EOpType::ME_PREPARELAYOUT:
				{
					check(!Item.bEvaluate);

					OP::MeshPrepareLayoutArgs Args = Program.GetOpArgs<OP::MeshPrepareLayoutArgs>(Item.At);
					PushOp(FScheduledOpInline(Args.Mesh, Item));
					//PushOp(FScheduledOpInline(Args.Layout, Item));

					StoreNone(Item);
					break;
				}
	
			case EOpType::ME_DIFFERENCE:
				{
					check(!Item.bEvaluate);

					const uint8* data = Program.GetOpArgsPointer(Item.At);

					OP::ADDRESS BaseAt = 0;
					FMemory::Memcpy(&BaseAt, data, sizeof(OP::ADDRESS)); 
					data += sizeof(OP::ADDRESS);

					OP::ADDRESS TargetAt = 0;
					FMemory::Memcpy(&TargetAt, data, sizeof(OP::ADDRESS)); 
					data += sizeof(OP::ADDRESS);

					PushOp(FScheduledOpInline(BaseAt, Item));
					PushOp(FScheduledOpInline(TargetAt, Item));

					StoreNone(Item);	
					break;
				}
	
			case EOpType::ME_MORPH:
				{
					check(!Item.bEvaluate);

					const uint8* Data = Program.GetOpArgsPointer(Item.At);

					OP::CONSTANT_STRING_INDEX NameAt = 0;
					FMemory::Memcpy(&NameAt, Data, sizeof(OP::CONSTANT_STRING_INDEX)); 
					Data += sizeof(OP::CONSTANT_STRING_INDEX);
					
					OP::ADDRESS FactorAt = 0;
					FMemory::Memcpy(&FactorAt, Data, sizeof(OP::ADDRESS)); 
					Data += sizeof(OP::ADDRESS);
			
					OP::ADDRESS BaseAt = 0;
					FMemory::Memcpy(&BaseAt, Data, sizeof(OP::ADDRESS)); 
					Data += sizeof(OP::ADDRESS);

					OP::ADDRESS TargetAt = 0;
					FMemory::Memcpy(&TargetAt, Data, sizeof(OP::ADDRESS)); 
					Data += sizeof(OP::ADDRESS);

					//PushOp(FScheduledOpInline(FactorAt, Item));
					PushOp(FScheduledOpInline(BaseAt, Item));
					PushOp(FScheduledOpInline(TargetAt, Item));

					StoreNone(Item);
					break;
				}
	
			case EOpType::ME_MERGE:
				{
					check(!Item.bEvaluate);

					OP::MeshMergeArgs Args = Program.GetOpArgs<OP::MeshMergeArgs>(Item.At);
					PushOp(FScheduledOpInline(Args.Base, Item));
					PushOp(FScheduledOpInline(Args.Added, Item));

					StoreNone(Item);
					break;
				}
	
			case EOpType::ME_MASKCLIPMESH:
				{
					check(!Item.bEvaluate);

					OP::MeshMaskClipMeshArgs Args = Program.GetOpArgs<OP::MeshMaskClipMeshArgs>(Item.At);
					PushOp(FScheduledOpInline(Args.source, Item));
					PushOp(FScheduledOpInline(Args.clip, Item));

					StoreNone(Item);
					break;
				}
	
			case EOpType::ME_MASKCLIPUVMASK:
				{
					check(!Item.bEvaluate);

					OP::MeshMaskClipUVMaskArgs Args = Program.GetOpArgs<OP::MeshMaskClipUVMaskArgs>(Item.At);
					PushOp(FScheduledOpInline(Args.Source, Item));
					PushOp(FScheduledOpInline(Args.UVSource, Item));
					PushOp(FScheduledOpInline(Args.MaskImage, Item));
					PushOp(FScheduledOpInline(Args.LayoutIndex, Item));

					StoreNone(Item);
					break;
				}
	
			case EOpType::ME_MASKDIFF:
				{
					check(!Item.bEvaluate);

					OP::MeshMaskDiffArgs Args = Program.GetOpArgs<OP::MeshMaskDiffArgs>(Item.At);
					PushOp(FScheduledOpInline(Args.Source, Item));
					PushOp(FScheduledOpInline(Args.Fragment, Item));

					StoreNone(Item);
					break;
				}

			case EOpType::ME_FORMAT:
				{
					check(!Item.bEvaluate);

					OP::MeshFormatArgs Args = Program.GetOpArgs<OP::MeshFormatArgs>(Item.At);
					PushOp(FScheduledOpInline(Args.source, Item));
					PushOp(FScheduledOpInline(Args.format, Item));

					StoreNone(Item);
					break;
				}
	
			case EOpType::ME_EXTRACTLAYOUTBLOCK:
				{
					check(!Item.bEvaluate);

					const uint8* Data = Program.GetOpArgsPointer(Item.At);

					OP::ADDRESS Source;
					FMemory::Memcpy( &Source, Data, sizeof(OP::ADDRESS) );
					Data += sizeof(OP::ADDRESS);
					
					PushOp(FScheduledOpInline(Source, Item));

					StoreNone(Item);
					break;
				}
	
			case EOpType::ME_TRANSFORM:
				{
					check(!Item.bEvaluate);

					OP::MeshTransformArgs Args = Program.GetOpArgs<OP::MeshTransformArgs>(Item.At);
					PushOp(FScheduledOpInline(Args.source, Item));
					//PushOp(FScheduledOpInline(Args.matrix, Item));

					StoreNone(Item);
					break;
				}
	
			case EOpType::ME_CLIPMORPHPLANE:
				{
					check(!Item.bEvaluate);

					OP::MeshClipMorphPlaneArgs Args = Program.GetOpArgs<OP::MeshClipMorphPlaneArgs>(Item.At);
					PushOp(FScheduledOpInline(Args.Source, Item));

					StoreNone(Item);
					break;
				}
			
			case EOpType::ME_CLIPWITHMESH:
				{
					check(!Item.bEvaluate);

					OP::MeshClipWithMeshArgs Args = Program.GetOpArgs<OP::MeshClipWithMeshArgs>(Item.At);
					PushOp(FScheduledOpInline(Args.Source, Item));
					PushOp(FScheduledOpInline(Args.ClipMesh, Item));

					StoreNone(Item);
					break;
				}
				
			case EOpType::ME_CLIPDEFORM:
				{
					check(!Item.bEvaluate);

					OP::MeshClipDeformArgs Args = Program.GetOpArgs<OP::MeshClipDeformArgs>(Item.At);
					PushOp(FScheduledOpInline(Args.mesh, Item));
					PushOp(FScheduledOpInline(Args.clipShape, Item));

					StoreNone(Item);
					break;
				}

			case EOpType::ME_APPLYPOSE:
				{
					check(!Item.bEvaluate);

					OP::MeshApplyPoseArgs Args = Program.GetOpArgs<OP::MeshApplyPoseArgs>(Item.At);
					PushOp(FScheduledOpInline(Args.base, Item));
					PushOp(FScheduledOpInline(Args.pose, Item));

					StoreNone(Item);
					break;
				}
	
			case EOpType::ME_BINDSHAPE:
				{
					check(!Item.bEvaluate);

					OP::MeshBindShapeArgs Args = Program.GetOpArgs<OP::MeshBindShapeArgs>(Item.At);
					PushOp(FScheduledOpInline(Args.mesh, Item));
					PushOp(FScheduledOpInline(Args.shape, Item));

					StoreNone(Item);
					break;
				}
	
			case EOpType::ME_APPLYSHAPE:
				{
					check(!Item.bEvaluate);

					OP::MeshApplyShapeArgs Args = Program.GetOpArgs<OP::MeshApplyShapeArgs>(Item.At);
					PushOp(FScheduledOpInline(Args.mesh, Item));
					PushOp(FScheduledOpInline(Args.shape, Item));

					StoreNone(Item);
					break;
				}
	
			case EOpType::ME_MORPHRESHAPE:
				{
					check(!Item.bEvaluate);

					OP::MeshMorphReshapeArgs Args = Program.GetOpArgs<OP::MeshMorphReshapeArgs>(Item.At);
					PushOp(FScheduledOpInline(Args.Morph, Item));
					PushOp(FScheduledOpInline(Args.Reshape, Item));

					StoreNone(Item);
					break;
				}
	
			case EOpType::ME_REMOVEMASK:
				{
					check(!Item.bEvaluate);

					const uint8* Data = Program.GetOpArgsPointer(Item.At);

					OP::ADDRESS Source;
					FMemory::Memcpy(&Source,Data,sizeof(OP::ADDRESS)); 
					Data += sizeof(OP::ADDRESS);

					PushOp(FScheduledOpInline(Source, Item));

					EFaceCullStrategy FaceCullStrategy;
					FMemory::Memcpy(&FaceCullStrategy, Data, sizeof(EFaceCullStrategy));
					Data += sizeof(EFaceCullStrategy);

					uint16 NumRemoves;
					FMemory::Memcpy(&NumRemoves,Data,sizeof(uint16)); 
					Data += sizeof(uint16);

					switch (Item.Stage)
					{
					case 0:
						{
							PushOp(FScheduledOpInline(Item, 1));

							for (uint16 Index = 0; Index < NumRemoves; ++Index)
							{
								OP::ADDRESS Condition;
								FMemory::Memcpy(&Condition, Data, sizeof(OP::ADDRESS)); 
								Data += sizeof(OP::ADDRESS);

								if (Condition)
								{
									PushOp(FScheduledOpInline(Condition, Item, true));								
								}

								OP::ADDRESS Mask;
								FMemory::Memcpy(&Mask, Data,sizeof(OP::ADDRESS)); 
								Data += sizeof(OP::ADDRESS);
							}

							break;
						}

					case 1:
						{
							for (uint16 Index = 0; Index < NumRemoves; ++Index)
							{
								OP::ADDRESS Condition;
								FMemory::Memcpy(&Condition,Data,sizeof(OP::ADDRESS)); 
								Data += sizeof(OP::ADDRESS);
								
								OP::ADDRESS Mask;
								FMemory::Memcpy(&Mask,Data,sizeof(OP::ADDRESS)); 
								Data += sizeof(OP::ADDRESS);

								bool bValue = true;
								if (Condition)
								{
								 	bValue = LoadBool(Condition);
								}
								
								if (bValue)
								{
									PushOp(FScheduledOpInline(Mask, Item));
								}
							}

							StoreNone(Item);
							break;
						}

					default:
						unimplemented()		
					}
					
					break;
				}

			case EOpType::ME_ADDMETADATA:
				{
					check(!Item.bEvaluate);

					const OP::MeshAddMetadataArgs OpArgs = Program.GetOpArgs<OP::MeshAddMetadataArgs>(Item.At);
					PushOp(FScheduledOpInline(OpArgs.Source, Item));

if (OpArgs.SkeletonId != PASSTHROUGH_ID_INVALID)
					{
						PassthroughObjectLoader->Add<USkeleton>(OpArgs.SkeletonId);
					}
					using OpEnumFlags = OP::MeshAddMetadataArgs::EnumFlags;

					if (OpArgs.PhysicsAssetId != PASSTHROUGH_ID_INVALID)
					{
						PassthroughObjectLoader->Add<UPhysicsAsset>(OpArgs.PhysicsAssetId);
					}

					if (EnumHasAnyFlags(OpArgs.Flags, OpEnumFlags::IsAdditionalPhysicsAssetList) &&
						Program.ConstantUInt32Lists.IsValidIndex(OpArgs.AdditionalPhysicsAssetsIds.ListAddress))
					{
						const TArray<uint32>& ConstantPassthroughIdList = Program.ConstantUInt32Lists[OpArgs.AdditionalPhysicsAssetsIds.ListAddress];
						
						for (uint32 PassthroughId : ConstantPassthroughIdList)
						{
							if (PassthroughId != PASSTHROUGH_ID_INVALID)
							{
								PassthroughObjectLoader->Add<UPhysicsAsset>(PassthroughId);
							}
						}
					}
					else if (EnumHasAnyFlags(OpArgs.Flags, OpEnumFlags::HasAdditionalPhysicsAsset))
					{
						PassthroughObjectLoader->Add<UPhysicsAsset>(OpArgs.AdditionalPhysicsAssetsIds.PassthroughID);
					}
					else
					{
						check(!EnumHasAnyFlags(OpArgs.Flags, OpEnumFlags::IsAdditionalPhysicsAssetList));
					}

					

					StoreNone(Item);
					break;
				}
				
			case EOpType::ME_PROJECT:
				{
					check(!Item.bEvaluate);

					OP::MeshProjectArgs Args = Program.GetOpArgs<OP::MeshProjectArgs>(Item.At);
					PushOp(FScheduledOpInline(Args.Mesh, Item));
					PushOp(FScheduledOpInline(Args.Projector, Item));

					StoreNone(Item);
					break;
				}

			case EOpType::ME_OPTIMIZESKINNING:
				{
					check(!Item.bEvaluate);
					
					OP::MeshOptimizeSkinningArgs Args = Program.GetOpArgs<OP::MeshOptimizeSkinningArgs>(Item.At);
					PushOp(FScheduledOpInline(Args.source, Item));

					StoreNone(Item);
					break;
				}

			case EOpType::ME_TRANSFORMWITHMESH:
				{
					check(!Item.bEvaluate);
					
					OP::MeshTransformWithinMeshArgs Args = Program.GetOpArgs<OP::MeshTransformWithinMeshArgs>(Item.At);
					PushOp(FScheduledOpInline(Args.sourceMesh, Item));
					PushOp(FScheduledOpInline(Args.boundingMesh, Item));
					//PushOp(FScheduledOpInline(Args.matrix, Item));

					StoreNone(Item);
					break;
				}

			case EOpType::ME_TRANSFORMWITHBONE:
				{
					check(!Item.bEvaluate);
					
					OP::MeshTransformWithBoneArgs Args = Program.GetOpArgs<OP::MeshTransformWithBoneArgs>(Item.At);
					PushOp(FScheduledOpInline(Args.SourceMesh, Item));
					//PushOp(FScheduledOpInline(Args.Matrix, Item));

					StoreNone(Item);
					break;
				}

			case EOpType::ME_SKELETALMESH_BREAK:
				{
					check(!Item.bEvaluate);
					
					OP::MeshSkeletalMeshBreakArgs Args = Program.GetOpArgs<OP::MeshSkeletalMeshBreakArgs>(Item.At);
					PushOp(FScheduledOpInline(Args.SkeletalMeshParameter, Item));

					StoreNone(Item);
					break;
				}
			
			
			case EOpType::IM_REFERENCE:
				{
					check(!Item.bEvaluate);
					
					OP::ResourceReferenceArgs Args = Program.GetOpArgs<OP::ResourceReferenceArgs>(Item.At);

					if (!Args.ForceLoad) // Not a passthrough. Only happens with None optimization.
					{
						PassthroughObjectLoader->Add<UTexture>(Args.ID);
					}

					StoreNone(Item);
					break;
				}
				
			case EOpType::IM_LAYERCOLOUR:
				{
					check(!Item.bEvaluate);
					
					OP::ImageLayerColourArgs Args = Program.GetOpArgs<OP::ImageLayerColourArgs>(Item.At);
					PushOp(FScheduledOpInline(Args.base, Item));
					PushOp(FScheduledOpInline(Args.mask, Item));
					//PushOp(FScheduledOpInline(Args.colour, Item));

					StoreNone(Item);
					break;
				}

			case EOpType::IM_LAYER:
				{
					check(!Item.bEvaluate);
					
					OP::ImageLayerArgs Args = Program.GetOpArgs<OP::ImageLayerArgs>(Item.At);	
					PushOp(FScheduledOpInline(Args.base, Item));
					PushOp(FScheduledOpInline(Args.mask, Item));
					PushOp(FScheduledOpInline(Args.blended, Item));

					StoreNone(Item);
					break;
				}

			case EOpType::IM_MULTILAYER:
				{
					check(!Item.bEvaluate);
					
					OP::ImageMultiLayerArgs Args = Program.GetOpArgs<OP::ImageMultiLayerArgs>(Item.At);

					switch (Item.Stage)
					{
					case 0:
						{
							PushOp(FScheduledOpInline(Item, 1));
							PushOp(FScheduledOpInline(Args.rangeSize, Item, true));
							PushOp(FScheduledOpInline(Args.base, Item));

							break;
						}

					case 1:
						{
							int32 NumIterations = 0;
							if (Args.rangeSize)
							{
								const EDataType RangeSizeType = GetOpDataType(Model->GetProgram().GetOpType(Args.rangeSize) );
								if (RangeSizeType == EDataType::Int)
								{
									NumIterations = LoadInt(Args.rangeSize);
								}
								else if (RangeSizeType == EDataType::Scalar)
								{
									NumIterations = LoadFloat(Args.rangeSize);
								}
							}

							for (int32 IterationIndex = 0; IterationIndex < NumIterations; ++IterationIndex)
							{
								ExecutionIndex Index = ProgramCache->GetRangeIndex(Item.ExecutionIndex);
								Index.SetFromModelRangeIndex(Args.rangeId, IterationIndex);

								FScheduledOpInline ItemCopy = Item;
								ItemCopy.ExecutionIndex = ProgramCache->GetRangeIndexIndex(Index);

								PushOp(FScheduledOpInline(Args.mask, Item));
								PushOp(FScheduledOpInline(Args.blended, Item));
							}

							StoreNone(Item);
							break;
						}

					default:
						unimplemented()
					}

					break;
				}

			case EOpType::IM_NORMALCOMPOSITE:
				{
					check(!Item.bEvaluate);
					
					OP::ImageNormalCompositeArgs Args = Program.GetOpArgs<OP::ImageNormalCompositeArgs>(Item.At);
					PushOp(FScheduledOpInline(Args.base, Item));
					PushOp(FScheduledOpInline(Args.normal, Item));

					StoreNone(Item);
					break;
				}
	
			case EOpType::IM_PIXELFORMAT:
				{
					check(!Item.bEvaluate);
					
					OP::ImagePixelFormatArgs Args = Program.GetOpArgs<OP::ImagePixelFormatArgs>(Item.At);
					PushOp(FScheduledOpInline(Args.source, Item));

					StoreNone(Item);
					break;
				}

			case EOpType::IM_MIPMAP:
				{
					check(!Item.bEvaluate);
					
					OP::ImageMipmapArgs Args = Program.GetOpArgs<OP::ImageMipmapArgs>(Item.At);
					PushOp(FScheduledOpInline(Args.source, Item));

					StoreNone(Item);
					break;
				}
	
			case EOpType::IM_RESIZE:
				{
					check(!Item.bEvaluate);
					
					OP::ImageResizeArgs Args = Program.GetOpArgs<OP::ImageResizeArgs>(Item.At);
					PushOp(FScheduledOpInline(Args.Source, Item));

					StoreNone(Item);
					break;
				}
	
			case EOpType::IM_RESIZELIKE:
				{
					check(!Item.bEvaluate);
					
					OP::ImageResizeLikeArgs Args = Program.GetOpArgs<OP::ImageResizeLikeArgs>(Item.At);
					PushOp(FScheduledOpInline(Args.Source, Item));
					PushOp(FScheduledOpInline(Args.SizeSource, Item));

					StoreNone(Item);
					break;
				}

			case EOpType::IM_RESIZEREL:
				{
					check(!Item.bEvaluate);
					
					OP::ImageResizeRelArgs Args = Program.GetOpArgs<OP::ImageResizeRelArgs>(Item.At);
					PushOp(FScheduledOpInline(Args.Source, Item));

					StoreNone(Item);
					break;
				}
	
			case EOpType::IM_BLANKLAYOUT:
				{
					check(!Item.bEvaluate);
					
					OP::ImageBlankLayoutArgs Args = Program.GetOpArgs<OP::ImageBlankLayoutArgs>(Item.At);
					PushOp(FScheduledOpInline(Args.Layout, Item));

					StoreNone(Item);
					break;
				}

			case EOpType::IM_COMPOSE:
				{
					check(!Item.bEvaluate);
					
					OP::ImageComposeArgs Args = Program.GetOpArgs<OP::ImageComposeArgs>(Item.At);
					//PushOp(FScheduledOpInline(Args.layout, Item));
					PushOp(FScheduledOpInline(Args.base, Item));
					PushOp(FScheduledOpInline(Args.blockImage, Item)); 
					//PushOp(FScheduledOpInline(Args.mask, Item)); 

					StoreNone(Item);
					break;
				}

			case EOpType::IM_MULTICOMPOSE:
			{
				OP::ImageMultiComposeArgs Args = Program.GetOpArgs<OP::ImageMultiComposeArgs>(Item.At);
				PushOp(FScheduledOpInline(Args.Base, Item));
				PushOp(FScheduledOpInline(Args.SourceImage, Item));

				StoreNone(Item);
				break;
			}
	
			case EOpType::IM_INTERPOLATE:
				{
					check(!Item.bEvaluate);
					
					OP::ImageInterpolateArgs Args = Program.GetOpArgs<OP::ImageInterpolateArgs>(Item.At);

					//PushOp(FScheduledOpInline(Args.Factor, Item));
					
					for (int32 ImageIndex = 0; ImageIndex < MUTABLE_OP_MAX_INTERPOLATE_COUNT; ++ImageIndex)
					{
						if (!Args.Targets[ImageIndex])
						{
							break;
						}

						PushOp(FScheduledOpInline(Args.Targets[ImageIndex], Item));
					}

					StoreNone(Item);
					break;
				}
	
			case EOpType::IM_SATURATE:
				{
					check(!Item.bEvaluate);
					
					OP::ImageSaturateArgs Args = Program.GetOpArgs<OP::ImageSaturateArgs>(Item.At);
					//PushOp(FScheduledOpInline(Args.Factor, Item, false));
					PushOp(FScheduledOpInline(Args.Base, Item));

					StoreNone(Item);
					break;
				}

			case EOpType::IM_LUMINANCE:
				{
					check(!Item.bEvaluate);
					
					OP::ImageLuminanceArgs Args = Program.GetOpArgs<OP::ImageLuminanceArgs>(Item.At);
					PushOp(FScheduledOpInline(Args.Base, Item));

					StoreNone(Item);
					break;
				}
	
			case EOpType::IM_SWIZZLE:
				{
					check(!Item.bEvaluate);
					
					OP::ImageSwizzleArgs Args = Program.GetOpArgs<OP::ImageSwizzleArgs>(Item.At);
				
					TArray<OP::ADDRESS, TFixedAllocator<4>> ValidArgs;
					for (int32 SourceIndex = 0; SourceIndex < 4; ++SourceIndex)
					{
						if (Args.sources[SourceIndex])
						{
							PushOp(FScheduledOpInline(Args.sources[SourceIndex], Item));
						}
					}

					StoreNone(Item);
					break;
				}
	
			case EOpType::IM_COLOURMAP:
				{
					check(!Item.bEvaluate);
					
					OP::ImageColourMapArgs Args = Program.GetOpArgs<OP::ImageColourMapArgs>(Item.At);
					PushOp(FScheduledOpInline(Args.Base, Item));
					//PushOp(FScheduledOpInline(Args.Mask, Item));
					//PushOp(FScheduledOpInline(Args.Map, Item));

					StoreNone(Item);
					break;
				}
	
			case EOpType::IM_BINARISE:
				{
					check(!Item.bEvaluate);
					
					OP::ImageBinariseArgs Args = Program.GetOpArgs<OP::ImageBinariseArgs>(Item.At);
					PushOp(FScheduledOpInline(Args.Base, Item));
					//PushOp(FScheduledOpInline(Args.Threshold, Item));

					StoreNone(Item);
					break;
				}
	
			case EOpType::IM_INVERT:
				{
					check(!Item.bEvaluate);
					
					OP::ImageInvertArgs Args = Program.GetOpArgs<OP::ImageInvertArgs>(Item.At);
					PushOp(FScheduledOpInline(Args.Base, Item));

					StoreNone(Item);
					break;
				}

			case EOpType::IM_PLAINCOLOUR:
				{
					check(!Item.bEvaluate);
					
					StoreNone(Item);
					break;
				}
	
			case EOpType::IM_CROP:
				{
					check(!Item.bEvaluate);
					
					OP::ImageCropArgs Args = Program.GetOpArgs<OP::ImageCropArgs>(Item.At);
					PushOp(FScheduledOpInline(Args.source, Item));

					StoreNone(Item);
					break;
				}
	
			case EOpType::IM_PATCH:
				{
					check(!Item.bEvaluate);
					
					OP::ImagePatchArgs Args = Program.GetOpArgs<OP::ImagePatchArgs>(Item.At);
					PushOp(FScheduledOpInline(Args.base, Item));
					PushOp(FScheduledOpInline(Args.patch, Item));

					StoreNone(Item);
					break;
				}
	
			case EOpType::IM_RASTERMESH:
				{
					check(!Item.bEvaluate);
					
					OP::ImageRasterMeshArgs Args = Program.GetOpArgs<OP::ImageRasterMeshArgs>(Item.At);
					PushOp(FScheduledOpInline(Args.mesh, Item));
					//PushOp(FScheduledOpInline(Args.image, Item));
					//PushOp(FScheduledOpInline(Args.angleFadeProperties, Item));
					//PushOp(FScheduledOpInline(Args.mask, Item));
					//PushOp(FScheduledOpInline(Args.projector, Item));

					StoreNone(Item);
					break;
				}

			case EOpType::IM_MAKEGROWMAP:
				{
					check(!Item.bEvaluate);
					
					OP::ImageMakeGrowMapArgs Args = Program.GetOpArgs<OP::ImageMakeGrowMapArgs>(Item.At);
					PushOp(FScheduledOpInline(Args.mask, Item));

					StoreNone(Item);
					break;
				}
	
			case EOpType::IM_DISPLACE:
				{
					check(!Item.bEvaluate);
					
					OP::ImageDisplaceArgs Args = Program.GetOpArgs<OP::ImageDisplaceArgs>(Item.At);
					PushOp(FScheduledOpInline(Args.Source, Item));
					//PushOp(FScheduledOpInline(Args.DisplacementMap, Item));

					StoreNone(Item);
					break;
				}
	
			case EOpType::IM_TRANSFORM:
				{
					check(!Item.bEvaluate);
					
					OP::ImageTransformArgs Args = Program.GetOpArgs<OP::ImageTransformArgs>(Item.At);
					PushOp(FScheduledOpInline(Args.Base, Item));
					//PushOp(FScheduledOpInline(Args.OffsetX, Item));
					//PushOp(FScheduledOpInline(Args.OffsetY, Item));
					//PushOp(FScheduledOpInline(Args.ScaleX, Item));
					//PushOp(FScheduledOpInline(Args.ScaleY, Item));
					//PushOp(FScheduledOpInline(Args.Rotation, Item));

					StoreNone(Item);
					break;
				}

			case EOpType::IM_PARAMETER_CONVERT:
				{
					check(!Item.bEvaluate);
					
					OP::ImageParameterConvertArgs Args = Program.GetOpArgs<OP::ImageParameterConvertArgs>(Item.At);
					PushOp(FScheduledOpInline(Args.ImageParameter, Item));

					StoreNone(Item);
					break;
				}
				
			case EOpType::LA_MERGE:
				{
					check(!Item.bEvaluate);
					
					OP::LayoutMergeArgs Args = Program.GetOpArgs<OP::LayoutMergeArgs>(Item.At);
					PushOp(FScheduledOpInline(Args.Base, Item));
					PushOp(FScheduledOpInline(Args.Added, Item));

					StoreNone(Item);
					break;
				}
	
			case EOpType::LA_PACK:
				{
					check(!Item.bEvaluate);
					
					OP::LayoutPackArgs Args = Program.GetOpArgs<OP::LayoutPackArgs>(Item.At);
					PushOp(FScheduledOpInline( Args.Source, Item));

					StoreNone(Item);
					break;
				}

			case EOpType::LA_FROMMESH:
				{
					check(!Item.bEvaluate);
					
					OP::LayoutFromMeshArgs Args = Program.GetOpArgs<OP::LayoutFromMeshArgs>(Item.At);
					PushOp(FScheduledOpInline(Args.Mesh, Item));

					StoreNone(Item);
					break;
				}

			case EOpType::LA_REMOVEBLOCKS:
				{
					check(!Item.bEvaluate);
					
					OP::LayoutRemoveBlocksArgs Args = Program.GetOpArgs<OP::LayoutRemoveBlocksArgs>(Item.At);
					PushOp(FScheduledOpInline(Args.Source, Item));
					PushOp(FScheduledOpInline(Args.ReferenceLayout, Item));

					StoreNone(Item);
					break;
				}
			
			case EOpType::NONE:
				{
					check(Item.At == 0);
					
					StoreNone(Item);
					break;
				}

			case EOpType::MI_CONSTANT:
				{
					check(!Item.bEvaluate);
					
					OP::MaterialConstantArgs Args = Program.GetOpArgs<OP::MaterialConstantArgs>(Item.At);
					PassthroughObjectLoader->Add<UMaterialInterface>(Args.ID);

					TManagedPtr<const FMaterial> Material = Program.ConstantMaterials[Args.Value];
					check(Material);

					StoreMaterial(Item, Material);
					break;
				}

			case EOpType::SC_MATERIAL_BREAK:
			case EOpType::IM_MATERIAL_BREAK:
			case EOpType::CO_MATERIAL_BREAK:
				{
					OP::MaterialBreakArgs Args = Program.GetOpArgs<OP::MaterialBreakArgs>(Item.At);

					switch (Item.Stage)
					{
						case 0:
						{
							// Push next stage
							PushOp(FScheduledOpInline(Item, 1));

							// Push Material Op
							PushOp(FScheduledOpInline(Args.Material, Item));

							break;
						}
						case 1:
						{
							TManagedPtr<const FMaterial> Material = LoadMaterial(Args.Material);
							const FName& ParameterName = Program.ConstantNames[Args.ParameterName];
							const FParameterKey ParameterKey = { ParameterName, Args.LayerIndex };
							const EOpType InputOpType = Program.GetOpType(Item.At);
							const EDataType InputDataType = GetOpDataType(InputOpType);

							switch (InputDataType)
							{
								case EDataType::Image:
								{
									const FMaterial::FImageParameterData* ImageParameterData = Material->ImageParameters.Find(ParameterKey);

									if (ImageParameterData)
									{
										const TVariant<OP::ADDRESS, TManagedPtr<const FImage>> ImageParameter = ImageParameterData->ImageParameter;

										if (ImageParameter.IsType<OP::ADDRESS>())
										{
											PushOp(FScheduledOpInline(ImageParameter.Get<OP::ADDRESS>(), Item));
										}
									}

									StoreNone(Item);
									break;
								}

								case EDataType::Scalar:
								case EDataType::Color:
								{
									StoreNone(Item);
									break;
								}

								default:
									unimplemented();
							}

							break;
						}
					}

					break;
				}

			case EOpType::SC_EXTERNAL:
			case EOpType::CO_EXTERNAL:
			case EOpType::IM_EXTERNAL:
			case EOpType::ME_EXTERNAL:
			case EOpType::MI_EXTERNAL:
			case EOpType::IS_EXTERNAL:
				{
					check(!Item.bEvaluate);
					
					const uint8* Data = Program.GetOpArgsPointer(Item.At);

					OP::ExternalArgs Args = Program.GetOpArgs<OP::ExternalArgs>(Item.At);
					Data += sizeof(OP::ExternalArgs);

					const FInstancedStruct& OperationInstancedStruct = Program.ExternalOperationProvider->Get(Item.At);
					if (!OperationInstancedStruct.IsValid()) // Plugin not loaded
					{
						StoreNone(Item);
						break;
					}

					const FExternalOperation* Operation = OperationInstancedStruct.GetPtr<FExternalOperation>();

					const TArray<TPair<FName, const UScriptStruct*>>& Inputs = Operation->GetInputs();
					if (Inputs.Num() != Args.NumOperants)
					{
						StoreNone(Item);
						break;
					}

					switch(Item.Stage)
					{
					case 0:
						{
							PushOp(FScheduledOpInline(Item.At, 1));

							for (int32 Index = 0; Index < Args.NumOperants; ++Index)
							{
								OP::ADDRESS OperantAt;
								FMemory::Memcpy(&OperantAt, Data, sizeof(OP::ADDRESS));
								Data += sizeof(OP::ADDRESS);

								PushOp(FScheduledOpInline(OperantAt, Item));
							}
							
							break;
						}

					case 1:
						{
							for (int32 Index = 0; Index < Args.NumOperants; ++Index)
							{
								OP::ADDRESS OperantAt;
								FMemory::Memcpy(&OperantAt, Data, sizeof(OP::ADDRESS));
								Data += sizeof(OP::ADDRESS);

								const EOpType InputOpType = Program.GetOpType(OperantAt);
								const EDataType InputDataType = GetOpDataType(InputOpType);
								switch (InputDataType)
								{
								case EDataType::Color:
								case EDataType::Image:
								case EDataType::Mesh:
								case EDataType::InstancedStruct:
								case EDataType::Scalar:
									// Nothing
									break;

								case EDataType::Material:
									LoadMaterial(OperantAt);
									break;

								default: 
									unimplemented();
								}
							}

							StoreNone(Item);
							break;
						}
						
					default:
						unimplemented()
					}
					
					break;
				}

			case EOpType::MI_SKELETALMESH_BREAK:
				{
					const OP::MaterialSkeletalMeshBreakArgs Args = Program.GetOpArgs<OP::MaterialSkeletalMeshBreakArgs>(Item.At);
					PushOp(FScheduledOpInline(Args.SkeletalMesh, Item));
					
					StoreMaterial(Item, MakeManaged<const FMaterial>());

					break;
				}
			
			case EOpType::MI_MODIFY:
			{
				OP::MaterialModifyArgs Args = Program.GetOpArgs<OP::MaterialModifyArgs>(Item.At);
				int32 ParameterCount = Args.NumParameters;

				switch (Item.Stage)
				{
					case 0:
					{
						// Push next stage
						PushOp(FScheduledOpInline(Item, 1));

						//Dynamic data can't be stored into arg structures
						const uint8* Data = Program.GetOpArgsPointer(Item.At);
						Data += sizeof(OP::MaterialModifyArgs);

						// First, Schedule the material
						PushOp(FScheduledOpInline(Args.Material, Item));

						// Store parameter names and schedule the parameter operations
						for (int32 ParameterIndex = 0; ParameterIndex < ParameterCount; ++ParameterIndex)
						{
							OP::ADDRESS NewName;
							FMemory::Memcpy(&NewName, Data, sizeof(OP::ADDRESS));
							Data += sizeof(OP::ADDRESS);

							int8 LayerIndex;
							FMemory::Memcpy(&LayerIndex, Data, sizeof(int8));
							Data += sizeof(int8);

							OP::ADDRESS NewParameterOperation;
							FMemory::Memcpy(&NewParameterOperation, Data, sizeof(OP::ADDRESS));
							Data += sizeof(OP::ADDRESS);

							// Skip 0 addresses since do not need to load anything
							if (NewParameterOperation == 0)
							{
								continue;
							}

							PushOp(FScheduledOpInline(NewParameterOperation, Item));

							// Evaluate non lazy branches here
							if (GetOpDataType(Program.GetOpType(NewParameterOperation)) == EDataType::Image)
							{
								// Jump Image Parameter Index
								Data += sizeof(int32);
							}
						}

						break;
					}
					case 1:
					{
						//Dynamic data can't be stored into arg structures
						const uint8* Data = Program.GetOpArgsPointer(Item.At);
						
						//Material
						Data += sizeof(OP::MaterialModifyArgs);

						// Pop Material Value
						TManagedPtr<const FMaterial> Material = LoadMaterial(Args.Material);

						// Store parameter names and schedule the parameter operations
						for (int32 ParameterIndex = 0; ParameterIndex < ParameterCount; ++ParameterIndex)
						{
							OP::ADDRESS NewName;
							FMemory::Memcpy(&NewName, Data, sizeof(OP::ADDRESS));
							Data += sizeof(OP::ADDRESS);

							int8 LayerIndex;
							FMemory::Memcpy(&LayerIndex, Data, sizeof(int8));
							Data += sizeof(int8);

							OP::ADDRESS ParameterOperation;
							FMemory::Memcpy(&ParameterOperation, Data, sizeof(OP::ADDRESS));
							Data += sizeof(OP::ADDRESS);

							// Skip 0 addresses since do not need to load anything
							if (ParameterOperation == 0)
							{
								continue;
							}

							EOpType OpType = Program.GetOpType(ParameterOperation);
							EDataType DataType = GetOpDataType(OpType);

							// Evaluate non lazy branches here
							if (DataType == EDataType::Image)
							{
								// Jump Image Parameter Index
								Data += sizeof(int32);
							}
						}

						// Push material value
						StoreMaterial(Item, Material);
						break;
					}
				}

				break;
			}

			default:
				unimplemented();
			}
		}

		check(Stack.Num() <= 1);

		return Stack.Num() ? LoadInstance(Root) : MakeManaged<FInstance>();
	}
}
