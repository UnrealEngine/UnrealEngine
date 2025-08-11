// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Video/VideoEncoder.h"
#include "Video/Resources/VideoResourceCUDA.h"
#include "Video/VideoResource.h"
#include "NVENC.h"
#include "Video/Encoders/Configs/VideoEncoderConfigNVENC.h"
#include "Templates/AlignmentTemplates.h"
#include "Templates/RefCounting.h"
#include "Containers/Queue.h"

#if PLATFORM_WINDOWS
	#include "Video/Resources/D3D/VideoResourceD3D.h"
#endif // PLATFORM_WINDOWS

#if PLATFORM_WINDOWS
namespace AVUtils
{
	const FString AVGetComErrorDescription(HRESULT Res);
}
#endif

/**
 * This class is the core of the NVENC encoder logic.
 * It is embedded inside NVCodecEncoders using composition instead of inheritance because templates + inheritance was bit messy here where we need concrete types.
 **/
class NVENC_API FEncoderNVENC
{
private:
	uint32 MaxDeviceEncodeWidth = 0;
	uint32 MaxDeviceEncodeHeight = 0;
	bool bHasMaxDeviceResolution = false;

	void SetMaxResolution(FVideoEncoderConfigNVENC& PendingConfig);
	void GetMaxDeviceEncodeResolution(const FVideoEncoderConfigNVENC& PendingConfig);

public:
	FEncoderNVENC() = default;
	virtual ~FEncoderNVENC() = default;

protected:
	NV_ENC_DEVICE_TYPE  SessionDeviceType;
	void* SessionDevice;

	void* Encoder = nullptr;
	TQueue<FVideoPacket> Packets;

	FAVResult ReOpen();
	FAVResult Open(TSharedRef<FAVDevice> const& NewDevice, TSharedRef<FAVInstance> const& NewInstance, NV_ENC_OPEN_ENCODE_SESSION_EX_PARAMS& EncoderSessionParams);
	FAVResult ApplyConfig(FVideoEncoderConfigNVENC const& AppliedConfig, FVideoEncoderConfigNVENC& PendingConfig);
	FAVResult SendFrame(NV_ENC_PIC_PARAMS& Input, NV_ENC_LOCK_BITSTREAM& BitstreamLock);
	FAVResult ReceivePacket(FVideoPacket& OutPacket);

	//
	virtual bool IsOpen() const = 0;
	virtual void Close() = 0;
	virtual	bool IsInitialized() const = 0;
	virtual FAVResult OnPostInitialization(FVideoEncoderConfigNVENC& PendingConfig) { return EAVResult::Success; }
	//

	FAVResult RegisterResource(NV_ENC_REGISTER_RESOURCE& OutRegisterResource, NV_ENC_INPUT_RESOURCE_TYPE ResourceType, NV_ENC_BUFFER_FORMAT ResourceFormat, void* Resource, uint32 Width, uint32 Height, uint32 Stride, NV_ENC_BUFFER_USAGE BufferUsage);
	FAVResult UnregisterResource(NV_ENC_REGISTERED_PTR RegisteredResource);
	FAVResult MapResource(NV_ENC_MAP_INPUT_RESOURCE& OutMapResource, NV_ENC_REGISTERED_PTR RegisteredResource);
	FAVResult UnmapResource(NV_ENC_INPUT_PTR MappedResource);

	int GetCapability(GUID EncodeGUID, NV_ENC_CAPS CapsToQuery) const;
};

/**
 *  An AVCodecs VideoEncoder that takes a FVideoResourceCUDA.
 **/
class NVENC_API FVideoEncoderNVENCCUDA : public TVideoEncoder<FVideoResourceCUDA, FVideoEncoderConfigNVENC>, public FEncoderNVENC
{
private:
	NV_ENC_OUTPUT_PTR Buffer = nullptr;

public:
	FVideoEncoderNVENCCUDA() = default;
	virtual ~FVideoEncoderNVENCCUDA() override;

	// Begin TVideoEncoder interface
	virtual FAVResult Open(TSharedRef<FAVDevice> const& NewDevice, TSharedRef<FAVInstance> const& NewInstance) override;
	virtual void Close() override;
	virtual bool IsOpen() const override;
	virtual FAVResult ApplyConfig() override;
	virtual FAVResult SendFrame(TSharedPtr<FVideoResourceCUDA> const& Resource, uint32 Timestamp, bool bForceKeyframe = false) override;
	virtual FAVResult ReceivePacket(FVideoPacket& OutPacket) override;
	// End TVideoEncoder interface

	// Begin FEncoderNVENC interface
	virtual	bool IsInitialized() const override;
	virtual FAVResult OnPostInitialization(FVideoEncoderConfigNVENC& PendingConfig) override;
	// End FEncoderNVENC interface

private:
	void DebugDumpFrame(TSharedPtr<FVideoResourceCUDA> const& Resource, uint32 Timestamp);
};

#if PLATFORM_WINDOWS
/**
 *  An AVCodecs VideoEncoder that takes a FVideoResourceD3D11.
 **/
class NVENC_API FVideoEncoderNVENCD3D11 : public TVideoEncoder<FVideoResourceD3D11, FVideoEncoderConfigNVENC>, public FEncoderNVENC
{
private:
	TRefCountPtr<ID3D11Device> EncoderDevice;
	TRefCountPtr<ID3D11DeviceContext> EncoderDeviceContext;

	NV_ENC_OUTPUT_PTR Buffer = nullptr;

public:
	FVideoEncoderNVENCD3D11() = default;
	virtual ~FVideoEncoderNVENCD3D11() override;

	// Begin TVideoEncoder interface
	virtual FAVResult Open(TSharedRef<FAVDevice> const& NewDevice, TSharedRef<FAVInstance> const& NewInstance) override;
	virtual void Close() override;
	virtual bool IsOpen() const override;
	virtual FAVResult ApplyConfig() override;
	virtual FAVResult SendFrame(TSharedPtr<FVideoResourceD3D11> const& Resource, uint32 Timestamp, bool bForceKeyframe = false) override;
	virtual FAVResult ReceivePacket(FVideoPacket& OutPacket) override;
	// End TVideoEncoder interface

	// Begin FEncoderNVENC interface
	virtual	bool IsInitialized() const override;
	virtual FAVResult OnPostInitialization(FVideoEncoderConfigNVENC& PendingConfig) override;
	// End FEncoderNVENC interface
};

/**
 *  An AVCodecs VideoEncoder that takes a FVideoResourceD3D12.
 **/
class NVENC_API FVideoEncoderNVENCD3D12 : public TVideoEncoder<FVideoResourceD3D12, FVideoEncoderConfigNVENC>, public FEncoderNVENC
{
private:
	TRefCountPtr<ID3D12Fence> InputFence;
	int64 InputFenceVal = 0;

	TRefCountPtr<ID3D12Fence> OutputFence;
	int64 OutputFenceVal = 0;

	TRefCountPtr<ID3D12Resource> OutputBitstreamResource;

public:
	FVideoEncoderNVENCD3D12() = default;
	virtual ~FVideoEncoderNVENCD3D12() override;

	// Begin TVideoEncoder interface
	virtual FAVResult Open(TSharedRef<FAVDevice> const& NewDevice, TSharedRef<FAVInstance> const& NewInstance) override;
	virtual void Close() override;
	virtual bool IsOpen() const override;
	virtual FAVResult ApplyConfig() override;
	virtual FAVResult SendFrame(TSharedPtr<FVideoResourceD3D12> const& Resource, uint32 Timestamp, bool bForceKeyframe = false) override;
	virtual FAVResult ReceivePacket(FVideoPacket& OutPacket) override;
	// End TVideoEncoder interface

	// Begin FEncoderNVENC interface
	virtual	bool IsInitialized() const override;
	virtual FAVResult OnPostInitialization(FVideoEncoderConfigNVENC& PendingConfig) override;
	// End FEncoderNVENC interface
};
#endif // PLATFORM_WINDOWS