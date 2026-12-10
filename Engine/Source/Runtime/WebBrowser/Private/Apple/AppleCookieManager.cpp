// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AppleCookieManager.h"

#if PLATFORM_MAC
#include "Mac/MacSystemIncludes.h"
#endif

#if PLATFORM_IOS || PLATFORM_MAC
#import <Foundation/Foundation.h>
#include "Apple/AppleAsyncTask.h"
#include "WebBrowserLog.h"

#include <atomic>

#if !PLATFORM_TVOS
#import "WebKit/WebKit.h"

WKWebsiteDataStore* FAppleCookieManager::GetAssiciatedWebsiteDataStore()
{
	if (@available(macOS 14.0, iOS 17.0, *))
	{
		return [WKWebsiteDataStore dataStoreForIdentifier: CookieManagerIdentifier];
	}
	return [WKWebsiteDataStore defaultDataStore];
}
#endif

NSUUID *FAppleCookieManager::CookieManagerIdentifier = [[NSUUID alloc] initWithUUIDString: @"0986df82-fc1b-4dd1-864d-e149a7e79119"];

FAppleCookieManager::FAppleCookieManager()
{
}

FAppleCookieManager::~FAppleCookieManager()
{
}

void FAppleCookieManager::SetCookie(const FString& URL, const FCookie& Cookie, TFunction<void(bool)> Completed)
{
	// not implemented
	if (Completed)
	{
		Completed(false);
	}
}

#if !PLATFORM_TVOS

namespace AppleCookieManagerPrivate
{
	struct FDeleteRequest
	{
		FString URL;
		TFunction<void(int)> Completed;
	};

	/**
	 * Every cookie manager shares the one data store named by CookieManagerIdentifier, so this state
	 * belongs to the store rather than to any single manager instance. It is only ever touched on the
	 * main queue.
	 */
	static TArray<FDeleteRequest> PendingRequests;
	static bool bRequestInFlight = false;

	static void StartNextRequest();

	static void FinishRequest(WKWebsiteDataStore* DataStore, TFunction<void(int)> Completed, int32 DeletedCount)
	{
		dispatch_async(dispatch_get_main_queue(), ^
		{
			[DataStore release];

			if (Completed)
			{
				// Notify on the game thread
				[FAppleAsyncTask CreateTaskWithBlock:^bool(void)
				{
					Completed(DeletedCount);
					return true;
				}];
			}

			bRequestInFlight = false;
			StartNextRequest();
		});
	}

	static void StartNextRequest()
	{
		if (bRequestInFlight || PendingRequests.Num() == 0)
		{
			return;
		}

		bRequestInFlight = true;

		const FString URL = PendingRequests[0].URL;
		TFunction<void(int)> Completed = PendingRequests[0].Completed;
		PendingRequests.RemoveAt(0);

		// Hold the data store, not just its cookie store. Retaining the child WKHTTPCookieStore does
		// not keep the owning WKWebsiteDataStore and its network session alive, and there could be no live WKWebView 
		// holding one either. Released once the request has completed.
		WKWebsiteDataStore* DataStore = [FAppleCookieManager::GetAssiciatedWebsiteDataStore() retain];
		WKHTTPCookieStore* CookieStore = DataStore.httpCookieStore;

		[CookieStore getAllCookies: ^(NSArray<NSHTTPCookie*>* Cookies)
		{
			const bool bMatchEveryCookie = URL.IsEmpty();

			NSMutableArray<NSHTTPCookie*>* Matching = [NSMutableArray arrayWithCapacity: Cookies.count];
			for (NSHTTPCookie* Cookie in Cookies)
			{
				const FString CookieUrl = FString([Cookie domain]) + FString([Cookie path]);
				if (bMatchEveryCookie || CookieUrl.Contains(URL))
				{
					[Matching addObject: Cookie];
				}
			}

			const int32 MatchCount = (int32)Matching.count;
			UE_LOGF(LogWebBrowser, Log, "Deleting %d of %d cookies for '%ls'", MatchCount, (int32)Cookies.count, *URL);

			if (MatchCount == 0)
			{
				FinishRequest(DataStore, Completed, 0);
				return;
			}

			TSharedPtr<std::atomic<int32>> Remaining = MakeShared<std::atomic<int32>>(MatchCount);
			for (NSHTTPCookie* Cookie in Matching)
			{
				[CookieStore deleteCookie: Cookie completionHandler: ^
				{
					if (Remaining->fetch_sub(1) == 1)
					{
						FinishRequest(DataStore, Completed, MatchCount);
					}
				}];
			}
		}];
	}
}

#endif // !PLATFORM_TVOS

void FAppleCookieManager::DeleteCookies(const FString& URL, const FString& CookieName, TFunction<void(int)> Completed)
{
#if !PLATFORM_TVOS
	AppleCookieManagerPrivate::FDeleteRequest Request;
	Request.URL = URL;
	Request.Completed = MoveTemp(Completed);

	dispatch_async(dispatch_get_main_queue(), ^
	{
		AppleCookieManagerPrivate::PendingRequests.Add(Request);
		AppleCookieManagerPrivate::StartNextRequest();
	});
#endif
}

#endif
