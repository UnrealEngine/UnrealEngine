// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/Platform.h"

#define UE_API HTTP_API

/**
 * Universal HTTP Constants
 */
struct FHttpConstants
{
	/** Basic auth */
	static UE_API const TCHAR* const AUTH_BASIC;
	/** Bearer auth */
	static UE_API const TCHAR* const AUTH_BEARER;

	/** DELETE */
	static UE_API const TCHAR* const VERB_DELETE;
	/** GET */
	static UE_API const TCHAR* const VERB_GET;
	/** HEAD */
	static UE_API const TCHAR* const VERB_HEAD;
	/** PATCH */
	static UE_API const TCHAR* const VERB_PATCH;
	/** POST */
	static UE_API const TCHAR* const VERB_POST;
	/** PUT */
	static UE_API const TCHAR* const VERB_PUT;

	/** Accept */
	static UE_API const TCHAR* const HEADER_ACCEPT;
	/** Accept-Encoding */
	static UE_API const TCHAR* const HEADER_ACCEPT_ENCODING;
	/** Authorization */
	static UE_API const TCHAR* const HEADER_AUTHORIZATION;
	/** 
	 * Content-Encoding, use with caution for request content encoding: make sure web server actually 
	 * support to decode it and be malicious payload proof. When MEDIAENCODING_GZIP(gzip) is set in request 
	 * header, the request payload will be compressed in http thread, so it doesn't need to be compressed
	 * by user code in advance. In-memory payloads which already start with a gzip header, and streamed payloads
	 * (file or archive), are sent as-is.
	 */
	static UE_API const TCHAR* const HEADER_CONTENT_ENCODING;
	/** Content-Length */
	static UE_API const TCHAR* const HEADER_CONTENT_LENGTH;
	/** Content-Type */
	static UE_API const TCHAR* const HEADER_CONTENT_TYPE;
	/** Server Date */
	static UE_API const TCHAR* const HEADER_DATE;
	/** User Agent */
	static UE_API const TCHAR* const HEADER_USER_AGENT;

	/** application/json */
	static UE_API const TCHAR* const MEDIATYPE_JSON;
	/** application/x-www-form-urlencoded */
	static UE_API const TCHAR* const MEDIATYPE_FORM_URLENCODED;
	/** application/octet-stream */
	static UE_API const TCHAR* const MEDIATYPE_OCTET_STREAM;

	/** gzip */
	static UE_API const TCHAR* const MEDIAENCODING_GZIP;

	/** version */
	static UE_API const TCHAR* const VERSION_2TLS;
	static UE_API const TCHAR* const VERSION_1_1;
};

#undef UE_API
