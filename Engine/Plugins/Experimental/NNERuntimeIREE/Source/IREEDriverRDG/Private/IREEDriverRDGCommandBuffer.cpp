// Copyright Epic Games, Inc. All Rights Reserved.

#include "IREEDriverRDGCommandBuffer.h"

#ifdef WITH_IREE_DRIVER_RDG

#include "IREEDriverRDGBuffer.h"
#include "IREEDriverRDGExecutable.h"
#include "IREEDriverRDGLog.h"
#include "NNERuntimeIREEShader.h"
#include "NNERuntimeIREEShaderShared.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"

#include "ShaderParameterMetadataBuilder.h"

DECLARE_GPU_STAT_NAMED(FCommandBufferDispatch, TEXT("CommandBuffer.Dispatch"));
namespace UE::IREE::HAL::RDG
{

namespace Private
{

struct FBinding
{
	FRDGBufferRef Buffer = nullptr;
};

class FCommandBuffer
{
public:
	static iree_status_t Create(iree_allocator_t HostAllocator,
								iree_hal_device_t* Device,
								iree_hal_command_buffer_mode_t Mode,
								iree_hal_command_category_t CommandCategories,	
								iree_hal_queue_affinity_t QueueAffinity,
								iree_host_size_t BindingCapacity,
								iree_hal_command_buffer_t** OutCommandBuffer)
	{
		check(OutCommandBuffer);
		UE_LOG(LogIREEDriverRDG, Display, TEXT("%s"), StringCast<TCHAR>(__FUNCTION__).Get());

		FCommandBuffer* CommandBuffer;
		IREE_RETURN_IF_ERROR(iree_allocator_malloc(HostAllocator, sizeof(*CommandBuffer), (void**)&CommandBuffer));
		iree_hal_command_buffer_initialize(Device, Mode, CommandCategories,
											QueueAffinity, BindingCapacity,
											&FCommandBuffer::VTable, &CommandBuffer->Base);
		CommandBuffer->HostAllocator = HostAllocator;
		CommandBuffer->Device = Device;

		*OutCommandBuffer = (iree_hal_command_buffer_t*)CommandBuffer;
		return iree_ok_status();
	}

	iree_status_t BindDescriptorSet(iree_hal_pipeline_layout_t* PipelineLayout, uint32 Set, iree_host_size_t BindingCount, const iree_hal_descriptor_set_binding_t* Bindings)
	{
		for (int i = 0; i < BindingCount; i++) {
			const iree_hal_descriptor_set_binding_t& IREEBinding = Bindings[i];

			check(IREEBinding.binding == i);
			check(IREEBinding.buffer);
			check(IREEBinding.offset == 0);

			FBinding Binding;
			Binding.Buffer = BufferHandle(IREEBinding.buffer);

			RecordedBindings.Add(Binding);
		}
		return iree_ok_status();
	}

	iree_status_t Dispatch(iree_hal_executable_t* Executable, int32 EntryPoint, uint32 WorkgroupX, uint32 WorkgroupY, uint32 WorkgroupZ)
	{
		// using namespace UE::IREEDriverRDGShaders::Internal;

		iree_hal_allocator_t* DeviceAllocator = iree_hal_device_allocator(Device);
		FRDGBuilder& GraphBuilder = DeviceAllocatorGetGraphBuilder(DeviceAllocator); // TODO 

		check(RecordedBindings.Num() == 3);

		{
			FRDGBufferDesc ACopyDesc = FRDGBufferDesc::CreateByteAddressDesc(RecordedBindings[0].Buffer->Desc.GetSize());
			FRDGBufferDesc BCopyDesc = FRDGBufferDesc::CreateByteAddressDesc(RecordedBindings[1].Buffer->Desc.GetSize());
			FRDGBufferDesc ResultCopyDesc = FRDGBufferDesc::CreateByteAddressDesc(RecordedBindings[2].Buffer->Desc.GetSize());

			FRDGBufferRef ACopy = GraphBuilder.CreateBuffer(ACopyDesc, TEXT("CopyA"));
			FRDGBufferRef BCopy = GraphBuilder.CreateBuffer(BCopyDesc, TEXT("CopyB"));
			FRDGBufferRef ResultCopy = GraphBuilder.CreateBuffer(ResultCopyDesc, TEXT("CopyResult"));

			AddCopyBufferPass(GraphBuilder, ACopy, RecordedBindings[0].Buffer);
			AddCopyBufferPass(GraphBuilder, BCopy, RecordedBindings[1].Buffer);

			const FNNERuntimeIREEResource& KernelResource = ExecutableGetResource(Executable);
			TShaderRef<FNNERuntimeIREEShader> Shader = KernelResource.GetShader(0);
			check(Shader.IsValid());

			FShaderParametersMetadata* ShaderParameterMetadata = nullptr;
			{
				FShaderParametersMetadataBuilder Builder;
				Builder.AddRDGBufferUAV(TEXT("_resource_var_0_0_"), TEXT("RWByteAddressBuffer"));
				Builder.AddRDGBufferUAV(TEXT("_resource_var_0_1_"), TEXT("RWByteAddressBuffer"));
				Builder.AddRDGBufferUAV(TEXT("_resource_var_0_2_"), TEXT("RWByteAddressBuffer"));

				ShaderParameterMetadata = Builder.Build(FShaderParametersMetadata::EUseCase::ShaderParameterStruct, TEXT("iree_add_parameters"));
			}

			FNNERuntimeIREEShader::FParameters *ShaderParameters = GraphBuilder.AllocParameters<FNNERuntimeIREEShader::FParameters>(ShaderParameterMetadata);
			{
				uint8* ShaderParameterDataPtr = (uint8*)ShaderParameters;
				const TArray<FShaderParametersMetadata::FMember> &Members = ShaderParameterMetadata->GetMembers();
				{
					FRDGBufferUAVRef* ElementPtr = (FRDGBufferUAVRef*)(ShaderParameterDataPtr + Members[0].GetOffset());
					*ElementPtr = GraphBuilder.CreateUAV(ACopy);
				}
				{
					FRDGBufferUAVRef* ElementPtr = (FRDGBufferUAVRef*)(ShaderParameterDataPtr + Members[1].GetOffset());
					*ElementPtr = GraphBuilder.CreateUAV(BCopy);
				}
				{
					FRDGBufferUAVRef* ElementPtr = (FRDGBufferUAVRef*)(ShaderParameterDataPtr + Members[2].GetOffset());
					*ElementPtr = GraphBuilder.CreateUAV(ResultCopy);
				}
			}

			RDG_EVENT_SCOPE_STAT(GraphBuilder, FCommandBufferDispatch, "CommandBuffer.Dispatch");
			RDG_GPU_STAT_SCOPE(GraphBuilder, FCommandBufferDispatch);

			FComputeShaderUtils::AddPass(
				GraphBuilder,
				RDG_EVENT_NAME("CommandBuffer.Dispatch"),
				ERDGPassFlags::Compute | ERDGPassFlags::NeverCull,
				Shader,
				ShaderParameterMetadata,
				ShaderParameters,
				FIntVector(WorkgroupX, WorkgroupY, WorkgroupZ));

			AddCopyBufferPass(GraphBuilder, RecordedBindings[2].Buffer, ResultCopy);
		}

		return iree_ok_status();
	}

private:
	static FCommandBuffer* Cast(iree_hal_command_buffer_t* CommandBuffer)
	{
		checkf(iree_hal_resource_is(CommandBuffer, &FCommandBuffer::VTable), TEXT("FCommandBuffer: type does not match"));
		return (FCommandBuffer*)CommandBuffer;
	}

	static void Destroy(iree_hal_command_buffer_t* BaseCommandBuffer)
	{
		UE_LOG(LogIREEDriverRDG, Display, TEXT("%s"), StringCast<TCHAR>(__FUNCTION__).Get());
		FCommandBuffer* CommandBuffer = Cast(BaseCommandBuffer);
		iree_allocator_free(CommandBuffer->HostAllocator, CommandBuffer);
	}

	static iree_status_t Begin(iree_hal_command_buffer_t* BaseCommandBuffer)
	{
		UE_LOG(LogIREEDriverRDG, Display, TEXT("%s"), StringCast<TCHAR>(__FUNCTION__).Get());
		//return iree_make_status(IREE_STATUS_UNIMPLEMENTED, __FUNCTION__);
		return iree_ok_status();
	}

	static iree_status_t End(iree_hal_command_buffer_t* BaseCommandBuffer)
	{
		UE_LOG(LogIREEDriverRDG, Display, TEXT("%s"), StringCast<TCHAR>(__FUNCTION__).Get());
		//return iree_make_status(IREE_STATUS_UNIMPLEMENTED, __FUNCTION__);
		return iree_ok_status();
	}

	static void BeginDebugGroup(iree_hal_command_buffer_t* BaseCommandBuffer,
											iree_string_view_t Label,
											iree_hal_label_color_t LabelColor,
											const iree_hal_label_location_t* Location)
	{
		UE_LOG(LogIREEDriverRDG, Display, TEXT("%s"), StringCast<TCHAR>(__FUNCTION__).Get());
	}

	static void EndDebugGroup(iree_hal_command_buffer_t* BaseCommandBuffer)
	{
		UE_LOG(LogIREEDriverRDG, Display, TEXT("%s"), StringCast<TCHAR>(__FUNCTION__).Get());
	}

	static iree_status_t ExecutionBarrier(iree_hal_command_buffer_t* BaseCommandBuffer,
											iree_hal_execution_stage_t SourceStageMask,
											iree_hal_execution_stage_t TargetStageMask,
											iree_hal_execution_barrier_flags_t Flags,
											iree_host_size_t MemoryBarrierCount,
											const iree_hal_memory_barrier_t* MemoryBarriers,
											iree_host_size_t BufferBarrierCount,
											const iree_hal_buffer_barrier_t* BufferBarriers)
	{
		UE_LOG(LogIREEDriverRDG, Display, TEXT("%s"), StringCast<TCHAR>(__FUNCTION__).Get());
		// return iree_make_status(IREE_STATUS_UNIMPLEMENTED, __FUNCTION__);
		return iree_ok_status();
	}

	static iree_status_t SignalEvent(iree_hal_command_buffer_t* BaseCommandBuffer,
										iree_hal_event_t* Event,
										iree_hal_execution_stage_t SourceStageMask)
	{
		UE_LOG(LogIREEDriverRDG, Display, TEXT("%s"), StringCast<TCHAR>(__FUNCTION__).Get());
		return iree_make_status(IREE_STATUS_UNIMPLEMENTED, __FUNCTION__);
	}

	static iree_status_t ResetEvent(iree_hal_command_buffer_t* BaseCommandBuffer,
									iree_hal_event_t* Event,
									iree_hal_execution_stage_t SourceStageMask)
	{
		UE_LOG(LogIREEDriverRDG, Display, TEXT("%s"), StringCast<TCHAR>(__FUNCTION__).Get());
		return iree_make_status(IREE_STATUS_UNIMPLEMENTED, __FUNCTION__);
	}

	static iree_status_t WaitEvents(iree_hal_command_buffer_t* BaseCommandBuffer,
									iree_host_size_t EventCount,
									const iree_hal_event_t** Events,
									iree_hal_execution_stage_t SourceStageMask,
									iree_hal_execution_stage_t TargetStageMask,
									iree_host_size_t MemoryBarrierCount,
									const iree_hal_memory_barrier_t* MemoryBarriers,
									iree_host_size_t BufferBarrierCount,
									const iree_hal_buffer_barrier_t* BufferBarriers)
	{
		UE_LOG(LogIREEDriverRDG, Display, TEXT("%s"), StringCast<TCHAR>(__FUNCTION__).Get());
		return iree_make_status(IREE_STATUS_UNIMPLEMENTED, __FUNCTION__);
	}

	static iree_status_t DiscardBuffer(iree_hal_command_buffer_t* BaseCommandBuffer,
										iree_hal_buffer_t* Buffer)
	{
		UE_LOG(LogIREEDriverRDG, Display, TEXT("%s"), StringCast<TCHAR>(__FUNCTION__).Get());
		return iree_make_status(IREE_STATUS_UNIMPLEMENTED, __FUNCTION__);
	}

	static iree_status_t FillBuffer(iree_hal_command_buffer_t* BaseCommandBuffer,
									iree_hal_buffer_t* TargetBuffer,
									iree_device_size_t TargetOffset,
									iree_device_size_t Length,
									const void* Pattern,
									iree_host_size_t PatternLength)
	{
		UE_LOG(LogIREEDriverRDG, Display, TEXT("%s"), StringCast<TCHAR>(__FUNCTION__).Get());
		return iree_make_status(IREE_STATUS_UNIMPLEMENTED, __FUNCTION__);
	}

	static iree_status_t UpdateBuffer(iree_hal_command_buffer_t* BaseCommandBuffer,
										const void* SourceBuffer,
										iree_host_size_t SourceOffset,
										iree_hal_buffer_t* TargetBuffer,
										iree_device_size_t TargetOffset,
										iree_device_size_t Length)
	{
		UE_LOG(LogIREEDriverRDG, Display, TEXT("%s"), StringCast<TCHAR>(__FUNCTION__).Get());
		//return iree_make_status(IREE_STATUS_UNIMPLEMENTED, __FUNCTION__);
		return iree_ok_status();
	}

	static iree_status_t CopyBuffer(iree_hal_command_buffer_t* BaseCommandBuffer,
									iree_hal_buffer_t* SourceBuffer,
									iree_device_size_t SourceOffset,
									iree_hal_buffer_t* TargetBuffer,
									iree_device_size_t TargetOffset,
									iree_device_size_t Length)
	{
		UE_LOG(LogIREEDriverRDG, Display, TEXT("%s"), StringCast<TCHAR>(__FUNCTION__).Get());
		return iree_make_status(IREE_STATUS_UNIMPLEMENTED, __FUNCTION__);
	}

	static iree_status_t Collective(iree_hal_command_buffer_t* BaseCommandBuffer, iree_hal_channel_t* Channel, iree_hal_collective_op_t Op, uint32 Param, iree_hal_buffer_binding_t SendBinding, iree_hal_buffer_binding_t ReceiveBinding, iree_device_size_t ElementCount)
	{
		UE_LOG(LogIREEDriverRDG, Display, TEXT("%s"), StringCast<TCHAR>(__FUNCTION__).Get());
		return iree_make_status(IREE_STATUS_UNIMPLEMENTED, __FUNCTION__);
	}

	static iree_status_t PushConstants(iree_hal_command_buffer_t* BaseCommandBuffer, iree_hal_pipeline_layout_t* PipelineLayout, iree_host_size_t Ofsset, const void* Values, iree_host_size_t ValuesLength)
	{
		UE_LOG(LogIREEDriverRDG, Display, TEXT("%s"), StringCast<TCHAR>(__FUNCTION__).Get());
		return iree_make_status(IREE_STATUS_UNIMPLEMENTED, __FUNCTION__);
	}

	static iree_status_t PushDescriptorSet(iree_hal_command_buffer_t* BaseCommandBuffer, iree_hal_pipeline_layout_t* PipelineLayout, uint32 Set, iree_host_size_t BindingCount, const iree_hal_descriptor_set_binding_t* Bindings)
	{
		UE_LOG(LogIREEDriverRDG, Display, TEXT("%s"), StringCast<TCHAR>(__FUNCTION__).Get());
		
		return Cast(BaseCommandBuffer)->BindDescriptorSet(PipelineLayout, Set, BindingCount, Bindings);
	}

	static iree_status_t Dispatch(iree_hal_command_buffer_t* BaseCommandBuffer, iree_hal_executable_t* Executable, int32 EntryPoint, uint32 WorkgroupX, uint32 WorkgroupY, uint32 WorkgroupZ)
	{
		UE_LOG(LogIREEDriverRDG, Display, TEXT("%s"), StringCast<TCHAR>(__FUNCTION__).Get());
		
		return Cast(BaseCommandBuffer)->Dispatch(Executable, EntryPoint, WorkgroupX, WorkgroupY, WorkgroupZ);
	}

	static iree_status_t DispatchIndirect(iree_hal_command_buffer_t* BaseCommandBuffer,
											iree_hal_executable_t* Executable,
											int32 EntryPoint,
											iree_hal_buffer_t* WorkgroupsBuffer,
											iree_device_size_t WorkgroupsOffset)
	{
		UE_LOG(LogIREEDriverRDG, Display, TEXT("%s"), StringCast<TCHAR>(__FUNCTION__).Get());
		return iree_make_status(IREE_STATUS_UNIMPLEMENTED, __FUNCTION__);
	}
	static iree_status_t ExecuteCommands(iree_hal_command_buffer_t* BaseCommandBuffer,
											iree_hal_command_buffer_t* Commands,
											iree_hal_buffer_binding_table_t BindingTable)
	{
		UE_LOG(LogIREEDriverRDG, Display, TEXT("%s"), StringCast<TCHAR>(__FUNCTION__).Get());
		return iree_make_status(IREE_STATUS_UNIMPLEMENTED, __FUNCTION__);
	}
	
	 static const iree_hal_command_buffer_vtable_t VTable;

	iree_hal_command_buffer_t Base;
	iree_allocator_t HostAllocator;
	iree_hal_device_t* Device;

	TArray<FBinding> RecordedBindings;
};

const iree_hal_command_buffer_vtable_t FCommandBuffer::VTable = 
{
	.destroy = FCommandBuffer::Destroy,
	.begin = FCommandBuffer::Begin,
	.end = FCommandBuffer::End,
	.begin_debug_group = FCommandBuffer::BeginDebugGroup,
	.end_debug_group = FCommandBuffer::EndDebugGroup,
	.execution_barrier = FCommandBuffer::ExecutionBarrier,
	.signal_event = FCommandBuffer::SignalEvent,
	.reset_event = FCommandBuffer::ResetEvent,
	.wait_events = FCommandBuffer::WaitEvents,
	.discard_buffer = FCommandBuffer::DiscardBuffer,
	.fill_buffer = FCommandBuffer::FillBuffer,
	.update_buffer = FCommandBuffer::UpdateBuffer,
	.copy_buffer = FCommandBuffer::CopyBuffer,
	.collective = FCommandBuffer::Collective,
	.push_constants = FCommandBuffer::PushConstants,
	.push_descriptor_set = FCommandBuffer::PushDescriptorSet,
	.dispatch = FCommandBuffer::Dispatch,
	.dispatch_indirect = FCommandBuffer::DispatchIndirect,
	.execute_commands = FCommandBuffer::ExecuteCommands
};

} // namespace Private

iree_status_t CommandBufferCreate(
	iree_allocator_t HostAllocator,
	iree_hal_device_t* Device,
	iree_hal_command_buffer_mode_t Mode,
	iree_hal_command_category_t CommandCategories,	
	iree_hal_queue_affinity_t QueueAffinity,
	iree_host_size_t BindingCapacity,
	iree_hal_command_buffer_t** OutCommandBuffer)
{
	return Private::FCommandBuffer::Create(HostAllocator, Device, Mode, CommandCategories, QueueAffinity, BindingCapacity, OutCommandBuffer);
}

} // UE::IREE

#endif // WITH_IREE_DRIVER_RDG