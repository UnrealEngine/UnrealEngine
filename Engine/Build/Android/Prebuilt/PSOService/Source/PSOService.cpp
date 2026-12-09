// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*=============================================================================
	PSOService.cpp: Vulkan PSO compilation service
=============================================================================*/

#include <jni.h>
#include <android/log.h>
#include "vulkan/vulkan.h"
#include <vector>
#include <list>
#include <string>
#include <android/sharedmem.h>
#include <sys/mman.h>
#include <unistd.h>
#include <pthread.h>
#include <sys/resource.h>
#include <dirent.h>

#include <VulkanSerialization.h>

#define ENABLETRACING 0

#if ENABLETRACING
	#include <android/trace.h>
	#define BEGIN_TRACE(x) ATrace_beginSection(x)
	#define END_TRACE() ATrace_endSection()
#else
	#define BEGIN_TRACE(x) 
	#define END_TRACE() 
#endif


#define APPNAME "UEPSOService"

#define LOG_ERROR(...) __android_log_print(ANDROID_LOG_ERROR, APPNAME, ## __VA_ARGS__)
#ifdef NDEBUG
#define LOG_INFO(...)
#define LOG_VERBOSE(...)
#else
#define LOG_INFO(...) __android_log_print(ANDROID_LOG_DEBUG, APPNAME, ## __VA_ARGS__)
#define LOG_VERBOSE(...) __android_log_print(ANDROID_LOG_VERBOSE, APPNAME, ## __VA_ARGS__)
#endif

namespace UE { 
	namespace Jni {
		namespace PsoServices {
			struct FPsoProgramService
			{
				static constexpr const char* ClassName = "com/epicgames/unreal/psoservices/PSOProgramService";

				static void JNICALL NativeSetThreadPriority(JNIEnv* env, jobject thiz, jlong PriInfoIn);
				static void JNICALL InitVKDevice(JNIEnv* env, jobject thiz);
				static void JNICALL ShutdownVKDevice(JNIEnv* env, jobject thiz);
				static jint JNICALL CompileVKGFXPSOSHM(JNIEnv* env, jobject thiz, jint SHMemFD, jlong jPSOSize, jlong jPSOCacheDataSourceSize, jfloatArray jCompilationDuration);
			};

			static JNINativeMethod NativeMethods[] =
			{
				{"NativeSetThreadPriority", "(J)V"          , (void*)FPsoProgramService::NativeSetThreadPriority},
				{"InitVKDevice"           , "()V"           , (void*)FPsoProgramService::InitVKDevice},
				{"ShutdownVKDevice"       , "()V"           , (void*)FPsoProgramService::ShutdownVKDevice},
				{"CompileVKGFXPSOSHM"     , "(IJJ[F)I"      , (void*)FPsoProgramService::CompileVKGFXPSOSHM}
			};
		}
	}
}

JNIEXPORT jint JNI_OnLoad(JavaVM* vm, void* reserved)
{
	using namespace UE::Jni;

	JNIEnv* env;
	vm->GetEnv((void**)&env, JNI_VERSION_1_6);

	if (!env)
	{
		LOG_ERROR("Failed to get Java environment");
		return JNI_ERR;
	}

	jclass clazz = env->FindClass(PsoServices::FPsoProgramService::ClassName);

	if (!clazz)
	{
		LOG_ERROR("Failed to find Java class");
		return JNI_ERR;
	}

	jint result = env->RegisterNatives(clazz, PsoServices::NativeMethods, sizeof(PsoServices::NativeMethods) / sizeof(JNINativeMethod));

	env->DeleteLocalRef(clazz);

	if (result < 0)
	{
		LOG_ERROR("Failed to register native methods");
		return JNI_ERR;
	}

	return JNI_VERSION_1_6;
}

VKAPI_ATTR VkBool32 VKAPI_CALL VKValidationCallback(
	VkDebugReportFlagsEXT       flags,
	VkDebugReportObjectTypeEXT  objectType,
	uint64_t                    object,
	size_t                      location,
	int32_t                     messageCode,
	const char* pLayerPrefix,
	const char* pMessage,
	void* pUserData)
{
	LOG_INFO( "VK Validation: %s", pMessage);
	return VK_FALSE;
}

// gets current time in seconds
double now_s() 
{
	struct timespec res;
	clock_gettime(CLOCK_REALTIME, &res);
	return (double) res.tv_sec + (double) res.tv_nsec / 1e9;
}

class FVulkanPSOCompiler
{
	bool bInitialized = false;

	PFN_vkCreateRenderPass2KHR CreateRenderPass2Func = nullptr;

	// Handles we keep for multiple compilations
	VkDevice Device = VK_NULL_HANDLE;
	VkInstance Instance = VK_NULL_HANDLE;
	VkPipelineCache PipelineCache = VK_NULL_HANDLE;

	// Handles we reset for each pipeline
	VkShaderModule ShaderModules[FVulkanArchiveContext::MaxShaderCodeSlots] = {};
	VkDescriptorSetLayout DescriptorSetLayouts[FVulkanArchiveContext::MaxShaderCodeSlots] = {};
	VkPipelineLayout PipelineLayout = VK_NULL_HANDLE;
	VkRenderPass RenderPass = VK_NULL_HANDLE;
	VkPipeline Pipeline = VK_NULL_HANDLE;

public:
	static FVulkanPSOCompiler& Get()
	{
		static FVulkanPSOCompiler Single;
		return Single;
	}

	void InitDevice(const VkInstanceCreateInfo& InstanceCreateInfo, const VkPhysicalDeviceProperties2& PhysicalDeviceProperties, const VkDeviceCreateInfo& DeviceCreateInfo)
	{
		if (bInitialized)
		{
			return;
		}

		BEGIN_TRACE("InitDevice");

		bInitialized = true;

		bool bEnableValidation = false;
		for (uint32_t Idx = 0; Idx < InstanceCreateInfo.enabledLayerCount; ++Idx)
		{
			bEnableValidation = strcmp(InstanceCreateInfo.ppEnabledLayerNames[Idx], "VK_LAYER_KHRONOS_validation") == 0;

			if (bEnableValidation)
			{
				LOG_INFO( " VK_LAYER_KHRONOS_validation Validation Enabled");
				break;
			}
		}

		VkResult Result = vkCreateInstance(&InstanceCreateInfo, NULL, &Instance);
		if (Result != VK_SUCCESS)
		{
			LOG_ERROR( " Failed to Create VKInstance %d ", Result);
			exit(-1);
		}

		/* Load VK_EXT_debug_report entry points in debug builds */
		if (bEnableValidation)
		{
			PFN_vkCreateDebugReportCallbackEXT vkCreateDebugReportCallbackEXT = reinterpret_cast<PFN_vkCreateDebugReportCallbackEXT>(vkGetInstanceProcAddr(Instance, "vkCreateDebugReportCallbackEXT"));
			PFN_vkDebugReportMessageEXT vkDebugReportMessageEXT = reinterpret_cast<PFN_vkDebugReportMessageEXT>(vkGetInstanceProcAddr(Instance, "vkDebugReportMessageEXT"));
			PFN_vkDestroyDebugReportCallbackEXT vkDestroyDebugReportCallbackEXT = reinterpret_cast<PFN_vkDestroyDebugReportCallbackEXT>(vkGetInstanceProcAddr(Instance, "vkDestroyDebugReportCallbackEXT"));

			VkDebugReportCallbackCreateInfoEXT CallbackCreateInfo =
			{
				.sType = VK_STRUCTURE_TYPE_DEBUG_REPORT_CREATE_INFO_EXT,
				.pNext = nullptr,
				.flags = VK_DEBUG_REPORT_ERROR_BIT_EXT | VK_DEBUG_REPORT_WARNING_BIT_EXT,
				.pfnCallback = &VKValidationCallback,
				.pUserData = nullptr
			};

			/* Register the callback */
			VkDebugReportCallbackEXT Callback;
			Result = vkCreateDebugReportCallbackEXT(Instance, &CallbackCreateInfo, nullptr, &Callback);
			LOG_INFO( " Created Debug Hooks %d ", Result);
		}

		// Get the number of devices (GPUs) available.
		uint32_t GpuCount = 0;
		Result = vkEnumeratePhysicalDevices(Instance, &GpuCount, NULL);
		if (Result != VK_SUCCESS)
		{
			LOG_ERROR( " Failed to Enumerate Physical Devices 1 %d ", Result);
			exit(-1);
		}
		
		// Allocate space and get the list of devices.
		std::vector<VkPhysicalDevice> PhysicalDevices;
		PhysicalDevices.resize(GpuCount);
		Result = vkEnumeratePhysicalDevices(Instance, &GpuCount, PhysicalDevices.data());
		if (Result != VK_SUCCESS)
		{
			LOG_ERROR( " Failed to Enumerate Physical Devices 2 %d ", Result);
		}

		// Make sure we pick the same device as the engine
		VkPhysicalDevice PhysicalDevice = VK_NULL_HANDLE;
		for (uint32_t Idx = 0; Idx < GpuCount; Idx++)
		{
			VkPhysicalDeviceProperties CurrProperties;
			vkGetPhysicalDeviceProperties(PhysicalDevices[Idx], &CurrProperties);
			if ((PhysicalDeviceProperties.properties.vendorID == CurrProperties.vendorID) &&
				(PhysicalDeviceProperties.properties.deviceID == CurrProperties.deviceID))
			{
				PhysicalDevice = PhysicalDevices[Idx];
				break;
			}
		}

		Result = vkCreateDevice(PhysicalDevice, &DeviceCreateInfo, NULL, &Device);
		if (Result != VK_SUCCESS)
		{
			LOG_ERROR( " Failed to Create Device %d ", Result);
		}

		// With r.Vulkan.UseCoreStructs the engine does not enable VK_KHR_create_renderpass2 on a Vulkan 1.2+ device, and the
		// loader then only exposes the core entry point, so try that one first and fall back to the extension name.
		CreateRenderPass2Func = (PFN_vkCreateRenderPass2KHR)vkGetDeviceProcAddr(Device, "vkCreateRenderPass2");
		if (CreateRenderPass2Func == nullptr)
		{
			CreateRenderPass2Func = (PFN_vkCreateRenderPass2KHR)vkGetDeviceProcAddr(Device, "vkCreateRenderPass2KHR");
		}

		if (CreateRenderPass2Func == nullptr)
		{
			LOG_ERROR( "Failed getting pointer to vkCreateRenderPass2 ");
		}
		END_TRACE();
	}

	void InitShaderModule(uint32_t Slot, const uint32_t* Code, uint32_t CodeSize)
	{
		LOG_VERBOSE("ShaderModule[%u] %u", Slot, CodeSize);

		const VkShaderModuleCreateInfo ModuleCreateInfo = {
			.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
			.pNext = nullptr,
			.flags = 0,
			.codeSize = (size_t)CodeSize,
			.pCode = Code
		};

		vkCreateShaderModule(Device, &ModuleCreateInfo, nullptr, &ShaderModules[Slot]);
	}

	void InitLayouts(const VkDescriptorSetLayoutCreateInfo* DescriptorSetLayoutCreateInfos, VkPipelineLayoutCreateInfo& PipelineLayoutCreateInfo)
	{
		BEGIN_TRACE("InitRenderPass");

		if (PipelineLayoutCreateInfo.setLayoutCount > FVulkanArchiveContext::MaxShaderCodeSlots)
		{
			LOG_ERROR(" Overflow: setLayoutCount (%u) geater than MaxShaderCodeSlots (%u)!", PipelineLayoutCreateInfo.setLayoutCount, FVulkanArchiveContext::MaxShaderCodeSlots);
			exit(-1);
		}

		VkResult Result;
		for (uint32_t Idx = 0; Idx < PipelineLayoutCreateInfo.setLayoutCount; ++Idx)
		{
			Result = vkCreateDescriptorSetLayout(Device, &DescriptorSetLayoutCreateInfos[Idx], nullptr, &DescriptorSetLayouts[Idx]);
			if (Result != VK_SUCCESS)
			{
				LOG_ERROR(" vkCreateDescriptorSetLayout[%u] Failed %d ", Idx, Result);
				exit(-1);
			}
		}
		PipelineLayoutCreateInfo.pSetLayouts = DescriptorSetLayouts;

		Result = vkCreatePipelineLayout(Device, &PipelineLayoutCreateInfo, nullptr, &PipelineLayout);
		if (Result != VK_SUCCESS)
		{
			LOG_ERROR(" vkCreatePipelineLayout Failed %d ", Result);
			exit(-1);
		}

		END_TRACE();
	}

	void InitRenderPass(const VkRenderPassCreateInfo* RenderPassCreateInfo, const VkRenderPassCreateInfo2* RenderPassCreateInfo2)
	{
		BEGIN_TRACE("InitRenderPass");

		if (RenderPassCreateInfo2)
		{
			VkResult Result = CreateRenderPass2Func(Device, RenderPassCreateInfo2, nullptr, &RenderPass);
			if (Result != VK_SUCCESS)
			{
				LOG_ERROR(" vkCreateRenderPass2 Failed %d ", Result);
				exit(-1);
			}
		}
		else if (RenderPassCreateInfo)
		{
			VkResult Result = vkCreateRenderPass(Device, RenderPassCreateInfo, nullptr, &RenderPass);
			if (Result != VK_SUCCESS)
			{
				LOG_ERROR(" vkCreateRenderPass Failed %d ", Result);
				exit(-1);
			}
		}
		else
		{
			// Dynamic rendering
			LOG_VERBOSE("No render pass create infos, using dynamic rendering for this pipeline.");
		}

		END_TRACE();
	}

	void CompileGraphicsPipeline(VkGraphicsPipelineCreateInfo& GraphicsPipelineCreateInfo, const uint8_t* PSOCacheDataSource, uint64_t PSOCacheDataSourceSize)
	{
		BEGIN_TRACE("CompileGraphicsPipeline");

		VkResult Result;

		// Clear any existing cache
		DestroyPipelineCache();

		// Fill in the missing handles
		GraphicsPipelineCreateInfo.layout = PipelineLayout;
		GraphicsPipelineCreateInfo.renderPass = RenderPass;
		for (uint32_t Idx = 0; Idx < GraphicsPipelineCreateInfo.stageCount; Idx++)
		{
			const uint32_t Slot = FVulkanArchiveContext::ShaderStageToCodeSlot(GraphicsPipelineCreateInfo.pStages[Idx].stage);
			VkPipelineShaderStageCreateInfo* Stages = const_cast<VkPipelineShaderStageCreateInfo*>(GraphicsPipelineCreateInfo.pStages);
			Stages[Idx].module = ShaderModules[Slot];
		}

		if (PipelineCache == VK_NULL_HANDLE)
		{
			const VkPipelineCacheCreateInfo PipelineCacheCreateInfo = {
				.sType = VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO,
				.pNext = nullptr,
				.flags = 0,
				.initialDataSize = PSOCacheDataSourceSize,
				.pInitialData = PSOCacheDataSource
			};
			
			Result = vkCreatePipelineCache(Device, &PipelineCacheCreateInfo, nullptr, &PipelineCache);
			if (Result != VK_SUCCESS)
			{
				LOG_ERROR( " vkCreatePipelineCache Failed %d ", Result);
				exit(-1);
			}
		}

		Result = vkCreateGraphicsPipelines(Device, PipelineCache, 1, &GraphicsPipelineCreateInfo, nullptr, &Pipeline);
		if (Result != VK_SUCCESS)
		{
			LOG_ERROR( " vkCreateGraphicsPipelines Failed %d ", Result);
			exit(-1);
		}

		ResetHandles();

		END_TRACE();
	}

	void ResetHandles()
	{
		BEGIN_TRACE("ResetHandles");

		for (VkShaderModule& ShaderModule : ShaderModules)
		{
			if (ShaderModule)
			{
				vkDestroyShaderModule(Device, ShaderModule, nullptr);
				ShaderModule = VK_NULL_HANDLE;
			}
		}

		for (VkDescriptorSetLayout& DescriptorSetLayout : DescriptorSetLayouts)
		{
			if (DescriptorSetLayout)
			{
				vkDestroyDescriptorSetLayout(Device, DescriptorSetLayout, nullptr);
				DescriptorSetLayout = VK_NULL_HANDLE;
			}
		}

		if (PipelineLayout)
		{
			vkDestroyPipelineLayout(Device, PipelineLayout, nullptr);
			PipelineLayout = VK_NULL_HANDLE;
		}

		if (RenderPass)
		{
			vkDestroyRenderPass(Device, RenderPass, nullptr);
			RenderPass = VK_NULL_HANDLE;
		}

		if (Pipeline)
		{
			vkDestroyPipeline(Device, Pipeline, nullptr);
			Pipeline = VK_NULL_HANDLE;
		}

		END_TRACE();
	}

	void ShutDownDevice()
	{
		bInitialized = false;

		DestroyPipelineCache();

		if (Device)
		{
			vkDestroyDevice(Device, nullptr);
		}
		Device = VK_NULL_HANDLE;

		if (Instance)
		{
			vkDestroyInstance(Instance, nullptr);
		}
		Instance = VK_NULL_HANDLE;
	}

	void DestroyPipelineCache()
	{
		if (PipelineCache != VK_NULL_HANDLE)
		{
			vkDestroyPipelineCache(Device, PipelineCache, nullptr);
			PipelineCache = VK_NULL_HANDLE;
		}
	}

	// If BinaryData == nullptr then SizeINOUT is set.
	// If BinaryData != nullptr it is filled with the output, SizeINOUT specifies the size of BinaryData.
	uint32_t GetPSOBinarySize()
	{
		BEGIN_TRACE("GetPSOBinarySize");

		size_t Size = 0;
		VkResult Result = vkGetPipelineCacheData(Device, PipelineCache, &Size, nullptr);
		if (Result != VK_SUCCESS)
		{
			LOG_ERROR(" vkGetPipelineCacheData 1 Failed %d ", Result);
			exit(-1);
		}

		END_TRACE();

		return (uint32_t)Size;
	}

	void GetPSOBinaryData(char* BinaryData, uint32_t& SizeINOUT)
	{
		BEGIN_TRACE("GetPSOBinaryData");

		size_t Size = SizeINOUT;
		VkResult Result = vkGetPipelineCacheData(Device, PipelineCache, &Size, BinaryData);
		if (Result != VK_SUCCESS)
		{
			LOG_ERROR( " vkGetPipelineCacheData 2 Failed %d (%d,%zu)", Result, SizeINOUT, Size);
			exit(-1);
		}
		SizeINOUT = (uint32_t)Size;
		DestroyPipelineCache();

		END_TRACE();
	}

};

static void SetAffinity(pid_t ThreadId, const cpu_set_t& DesiredAffinitySet)
{
	int rescode = sched_setaffinity(ThreadId, sizeof(DesiredAffinitySet), &DesiredAffinitySet);
	if (rescode)
	{
		LOG_ERROR("set affinity %d, %d, %x, errno %d", rescode, ThreadId, *((int*)&DesiredAffinitySet), errno);
	}
#ifndef NDEBUG
	cpu_set_t TestAffinitySet;
	CPU_ZERO(&TestAffinitySet);
	rescode = sched_getaffinity(ThreadId, sizeof(TestAffinitySet), &TestAffinitySet);
	LOG_VERBOSE("affinity Info: tid %d, desired %x, set %x, rescode %d, errno %d", ThreadId, *((int*)&DesiredAffinitySet), *((int*)&TestAffinitySet), rescode, errno);
#endif
}

static void SetAffinityAllThreads(const cpu_set_t& DesiredAffinity)
{
	// this is required as some drivers have additional threads which need the same treatment.
	// we dont know what they are so all threads get hit, any new threads inherit the current settings.
	DIR* SelfTaskDirectory;
	struct dirent* Entry;

	static const char ThreadDir[] = "/proc/self/task";
	SelfTaskDirectory = opendir(ThreadDir);
	if (SelfTaskDirectory != NULL)
	{
		while ((Entry = readdir(SelfTaskDirectory)))
		{
			pid_t tid = strtol(Entry->d_name, nullptr, 10);
			if (tid)
			{
				SetAffinity(tid, DesiredAffinity);
			}
		}
		closedir(SelfTaskDirectory);
	}
	else
	{
		LOG_ERROR("set affinity failed to find thread dir %s", ThreadDir);
		SetAffinity(0, DesiredAffinity);
	}
}

void JNICALL UE::Jni::PsoServices::FPsoProgramService::NativeSetThreadPriority(JNIEnv* jenv, jobject thiz, jlong PriInfoIn)
{
	struct PrecompilePriInfo
	{
		PrecompilePriInfo(uint64_t InfoIn) : PriInfo(InfoIn) {}
		bool ShouldSetSchedPolicy() const	{ return PriInfo & (1 << 0); }
		bool ShouldSetNice() const			{ return PriInfo & (1 << 1); }
		bool ShouldSetAffinity() const		{ return PriInfo & (1 << 2); }

		char GetSchedPolicy() const			{ return (PriInfo << 8) & 0xff; }
		char GetSchedPolicyPri() const		{ return ((PriInfo << 16) & 0xff) - 128; }
		char GetNice() const				{ return ((PriInfo << 24) & 0xff) - 128; }
		uint32_t GetAffinity() const		{ return (PriInfo >> 32) & 0xFFFFFFFF; }

		uint64_t PriInfo = 0;
	};

	PrecompilePriInfo PriInfo(PriInfoIn);

	if(PriInfo.ShouldSetSchedPolicy())
	{
		int InitialPolicy;
		int NewPolicy = PriInfo.GetSchedPolicy();
		int SchedPri = PriInfo.GetSchedPolicyPri();

		struct sched_param Sched = { };
		pthread_t InThread = pthread_self();
		int getres = pthread_getschedparam(InThread, &InitialPolicy, &Sched);

		int primax = sched_get_priority_max(NewPolicy);
		int primin = sched_get_priority_min(NewPolicy);

		Sched.sched_priority = SchedPri < primin ? primin : (SchedPri > primax ? primax : SchedPri);

		LOG_VERBOSE("tinfo initial policy %d, desired %d, getres %d, errno %d, pridesired %d, primin %d primax %d", InitialPolicy, NewPolicy, getres, errno, Sched.sched_priority, primin, primax);

		int rescode = sched_setscheduler(0, NewPolicy, &Sched);
		if (rescode)
		{
			LOG_ERROR("setsched error %d, errno %d", rescode, errno);
		}
	}

	if (PriInfo.ShouldSetNice())
	{
		int Nice = PriInfo.GetNice();
		int InitialNice = getpriority(PRIO_PROCESS, 0);
		int rescode = setpriority(PRIO_PROCESS, 0, Nice);
		int resultNice = getpriority(PRIO_PROCESS, 0);
		if (rescode)
		{
			LOG_ERROR("setpriority failed. initial nice %d, desired %d, res %d, errno %d, result %d ", InitialNice, Nice, rescode, errno, resultNice);
		}
	}

	if (PriInfo.ShouldSetAffinity())
	{
		const uint32_t AffinityMask = PriInfo.GetAffinity();

		cpu_set_t DesiredAffinitySet;
		CPU_ZERO(&DesiredAffinitySet);
		if (AffinityMask == 0xFFFFFFFF)
		{
			memset(&DesiredAffinitySet, 0xff, sizeof(DesiredAffinitySet));
		}
		else
		{
			for (int i = 0; i < 32; i++)
			{
				if (AffinityMask & (1 << i))
				{
					CPU_SET(i, &DesiredAffinitySet);
				}
			}
		}
		SetAffinityAllThreads(DesiredAffinitySet);
	}
}

void JNICALL UE::Jni::PsoServices::FPsoProgramService::InitVKDevice(JNIEnv* jenv, jobject thiz)
{

}

void JNICALL UE::Jni::PsoServices::FPsoProgramService::ShutdownVKDevice(JNIEnv* jenv, jobject thiz)
{
	FVulkanPSOCompiler::Get().ShutDownDevice();
}

static const int GExitAfterJobCount = 0;
int GJobCount = 0;
void ExitTest()
{
	if (GExitAfterJobCount)
	{
		if (GJobCount == GExitAfterJobCount)
		{
			LOG_ERROR( " exit test! ");
			exit(-1);
		}
		GJobCount++;
	}
}



class FReadOnlyArchiveContext final : public FVulkanArchiveContext
{
public:
	FReadOnlyArchiveContext(const uint8_t* InSerializationData, size_t InSize)
		: FVulkanArchiveContext(false)
		, SerializationData(InSerializationData)
		, SerializationSize(InSize)
	{
	}

	virtual ~FReadOnlyArchiveContext() override
	{
		for (void* Ptr : Allocations)
		{
			free(Ptr);
		}
	}

	virtual void Serialize(void* Data, size_t Size) override
	{
		if (SerializationOffset + Size > SerializationSize)
		{
			LOG_ERROR("Serialized Vulkan archive out of bounds (%zu + %zu > %zu)!", SerializationOffset, Size, SerializationSize);
			exit(-1);
		}

		memcpy(Data, &SerializationData[SerializationOffset], Size);
		SerializationOffset += Size;
	}

	virtual void* Alloc(size_t Size, size_t Alignment) override
	{
		void* Ptr = memalign(Alignment, Size);
		Allocations.push_back(Ptr);
		return Ptr;
	}

	virtual void LogError(const char* Message) override
	{
		LOG_ERROR("%s", Message);
	}

private:
	std::vector<void*> Allocations;
	const uint8_t* SerializationData;
	const size_t SerializationSize;
	size_t SerializationOffset = 0;
};




// the shared mem version takes an FD and a bunch of offsets.
// another shared FD containing the result is returned.
jint JNICALL UE::Jni::PsoServices::FPsoProgramService::CompileVKGFXPSOSHM(JNIEnv* jenv, jobject thiz, jint SHMemFD, jlong jPSOSize, jlong jPSOCacheDataSourceSize, jfloatArray jCompilationDuration)
{
	ExitTest();

	double CompilationStartTime = now_s();

	{
		BEGIN_TRACE("CompileVKGFXPSOSHM");
		BEGIN_TRACE("CompileVKGFXPSOSHM_1");
		LOG_VERBOSE("SHMemFD %d ", SHMemFD);

		size_t memSize = ASharedMemory_getSize(SHMemFD);
		uint8_t* ParamsSharedBuffer = (uint8_t*)mmap(NULL, memSize, PROT_READ, MAP_SHARED, SHMemFD, 0);
		if (ParamsSharedBuffer == nullptr)
		{
			LOG_ERROR( "failed to map %zu input bytes (%d, %d)", memSize, SHMemFD, errno);
			exit(-1);
		}

		LOG_VERBOSE("ParamsSharedBuffer %zu, %p ", memSize, ParamsSharedBuffer);

		// Pick up the data and deserialize it into the pipeline creation structures

		const uint32_t SerializationSize = jPSOSize;
		uint64_t CurrOffset = 0;

		const uint8_t* SerializationData = ParamsSharedBuffer + CurrOffset;
		FReadOnlyArchiveContext Ctx(SerializationData, SerializationSize);
		CurrOffset += ((SerializationSize + 3u) & ~3ull);  // shader code is always 4byte aligned

		// Create the instance and device
		VkInstanceCreateInfo InstanceCreateInfo;
		VkPhysicalDeviceProperties2 PhysicalDeviceProperties;
		VkDeviceCreateInfo DeviceCreateInfo;
		VulkanArchive::SerializeDeviceCreateInfo(
			Ctx,
			InstanceCreateInfo,
			PhysicalDeviceProperties,
			DeviceCreateInfo);
		FVulkanPSOCompiler::Get().InitDevice(InstanceCreateInfo, PhysicalDeviceProperties, DeviceCreateInfo);

		// Deserialize all the pipeline's info
		const VkDescriptorSetLayoutCreateInfo* DescriptorSetLayoutCreateInfos = nullptr;
		VkPipelineLayoutCreateInfo PipelineLayoutCreateInfo;
		const VkRenderPassCreateInfo* RenderPassCreateInfo = nullptr;
		const VkRenderPassCreateInfo2* RenderPassCreateInfo2 = nullptr;
		VkGraphicsPipelineCreateInfo GraphicsPipelineCreateInfo;
		VulkanArchive::SerializeGraphicsPipelineCreateInfo(
			Ctx,
			DescriptorSetLayoutCreateInfos,
			PipelineLayoutCreateInfo,
			RenderPassCreateInfo,
			RenderPassCreateInfo2,
			GraphicsPipelineCreateInfo);

		// Create all the shader modules
		for (uint32_t Slot = 0; Slot < FVulkanArchiveContext::MaxShaderCodeSlots; ++Slot)
		{
			const uint32_t ShaderSize = *((const uint32_t*)(ParamsSharedBuffer + CurrOffset));
			CurrOffset += sizeof(ShaderSize);

			if (ShaderSize)
			{
				FVulkanPSOCompiler::Get().InitShaderModule(Slot, (uint32_t*)(ParamsSharedBuffer + CurrOffset), ShaderSize);
				CurrOffset += ShaderSize;
			}
		}

		// Create the descriptor set and pipeline layouts
		FVulkanPSOCompiler::Get().InitLayouts(DescriptorSetLayoutCreateInfos, PipelineLayoutCreateInfo);

		// Create the render pass
		FVulkanPSOCompiler::Get().InitRenderPass(RenderPassCreateInfo, RenderPassCreateInfo2);

		const uint8_t* PSOCacheDataSource = (const uint8_t*)ParamsSharedBuffer + CurrOffset;
		uint64_t PSOCacheDataSourceSize = jPSOCacheDataSourceSize;

		LOG_VERBOSE("PSOCacheDataSourceSize %lu", PSOCacheDataSourceSize);

		END_TRACE();
		FVulkanPSOCompiler::Get().CompileGraphicsPipeline(GraphicsPipelineCreateInfo, PSOCacheDataSource, PSOCacheDataSourceSize);

		munmap(ParamsSharedBuffer, memSize);
		END_TRACE();
	}

	BEGIN_TRACE("CompileVKGFXPSOSHM_GB");

	uint32_t Size = FVulkanPSOCompiler::Get().GetPSOBinarySize();

	static const uint32_t PageSize = sysconf(_SC_PAGESIZE);
	const uint32_t AllocSize = Size + sizeof(Size);
	const uint32_t AlignedSize = (((uint32_t)AllocSize + PageSize - 1) & ~(PageSize - 1));

	int SharedMemOutputFD = ASharedMemory_create("", AlignedSize);
	if( SharedMemOutputFD != -1)
	{
		BEGIN_TRACE("CompileVKGFXPSOSHM_GB_1");
		char* OutputSharedBuffer = (char*)mmap(NULL, AlignedSize, PROT_READ | PROT_WRITE, MAP_SHARED, SharedMemOutputFD, 0);
		END_TRACE();
		if (OutputSharedBuffer == nullptr)
		{
			LOG_ERROR( "out map failed (%d), shm %d, size %d, alloc %d", errno, SharedMemOutputFD, Size, AlignedSize);
			exit(-1);
		}
		memcpy(OutputSharedBuffer, &Size, sizeof(Size));
		FVulkanPSOCompiler::Get().GetPSOBinaryData(OutputSharedBuffer + sizeof(Size), Size);

		BEGIN_TRACE("CompileVKGFXPSOSHM_GB_3");

		// limit access to read only
		ASharedMemory_setProt(SharedMemOutputFD, PROT_READ);

		LOG_VERBOSE("success, shm %d, size %d, alloc %d", SharedMemOutputFD, Size, AlignedSize);

		munmap(OutputSharedBuffer, AlignedSize);
		END_TRACE();
	}
	else
	{
		LOG_ERROR( "Mem alloc %d bytes failed (errno %d) ", AllocSize, errno);
	}

	double CompilationDuration = now_s() - CompilationStartTime;

	float* CDA = jenv->GetFloatArrayElements(jCompilationDuration, nullptr);
	if (CDA != nullptr)
	{
		CDA[0] = (float)CompilationDuration;
		jenv->ReleaseFloatArrayElements(jCompilationDuration, CDA, 0);
	}

	END_TRACE();

	return SharedMemOutputFD;
}
