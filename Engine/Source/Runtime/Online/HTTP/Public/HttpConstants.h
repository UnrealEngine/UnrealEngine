// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "HAL/Platform.h"

/**
 * Universal HTTP Constants
 */
struct HTTP_API FHttpConstants
{
	/** Basic auth */
	static const TCHAR* const AUTH_BASIC;
	/** Bearer auth */
	static const TCHAR* const AUTH_BEARER;

	/** DELETE */
	static const TCHAR* const VERB_DELETE;
	/** GET */
	static const TCHAR* const VERB_GET;
	/** HEAD */
	static const TCHAR* const VERB_HEAD;
	/** PATCH */
	static const TCHAR* const VERB_PATCH;
	/** POST */
	static const TCHAR* const VERB_POST;
	/** PUT */
	static const TCHAR* const VERB_PUT;

	/** Accept */
	static const TCHAR* const HEADER_ACCEPT;
	/** Accept-Encoding */
	static const TCHAR* const HEADER_ACCEPT_ENCODING;
	/** Authorization */
	static const TCHAR* const HEADER_AUTHORIZATION;
	/** Content-Length */
	static const TCHAR* const HEADER_CONTENT_LENGTH;
	/** Content-Type */
	static const TCHAR* const HEADER_CONTENT_TYPE;
	/** Server Date */
	static const TCHAR* const HEADER_DATE;
	/** User Agent */
	static const TCHAR* const HEADER_USER_AGENT;

	/** application/json */
	static const TCHAR* const MEDIATYPE_JSON;
	/** application/x-www-form-urlencoded */
	static const TCHAR* const MEDIATYPE_FORM_URLENCODED;
	/** application/octet-stream */
	static const TCHAR* const MEDIATYPE_OCTET_STREAM;

	/** gzip */
	static const TCHAR* const MEDIAENCODING_GZIP;
};

