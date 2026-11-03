// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "FabCatalogTypes.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"

class IHttpRequest;

/**
 * Reads the Fab catalog and the signed-in user's library, and resolves downloads, over the
 * /p/agents routes.
 *
 * Everything is keyed on listing uids, and the server does the filtering. A listing reaches an
 * install through GetDownloadInfo, which resolves one format of it to a manifest or to files.
 *
 * These routes sit behind the ff_agents_api feature gate, which is refused as a 404 rather than a
 * 403 - so on an account without the flag every call here fails as though the thing asked for did
 * not exist. The status cannot tell the two apart, so DescribeFailure offers both readings and
 * passes on the server's own message, which is the only thing that can.
 *
 * Shared-from-this because completions arrive on a later tick, and a sign-in can settle after the
 * module has torn this down.
 */
class FFabCatalogClient : public TSharedFromThis<FFabCatalogClient>
{
public:
	/**
	 * Cancels every request still in flight without answering it. The module that issued them has
	 * shut down, a caller's delegate may belong to a module that has too, and a module unloaded after
	 * this would leave the completion pointing at freed code.
	 */
	~FFabCatalogClient();

	/**
	 * Searches the Fab catalog.
	 *
	 * Signing in is not required - the route authenticates optionally and answers anonymously
	 * without a bearer, at a lower throttle. A token is sent when one is available, because the
	 * results are the caller's own account's otherwise-identical view at the higher rate.
	 *
	 * One page only: the server applies the filters, so a first page of results is an answer rather
	 * than a fragment of one, and paging past it is the caller's decision to make with the returned
	 * cursor.
	 *
	 * OnComplete is invoked exactly once, on the game thread, while the module runs. A request still
	 * in flight when the module shuts down is cancelled without one.
	 */
	void SearchCatalog(const FFabCatalogSearchFilter& Filter, FFabCatalogSearchDelegate OnComplete);

	/**
	 * Fetches full detail for one listing.
	 *
	 * Live listings only: anything unpublished or private answers 404, which is indistinguishable by
	 * status from a uid that never existed. A mature listing the caller may not see answers 403,
	 * "Mature content hidden for user".
	 *
	 * Reports no engine versions, platforms or distribution method - see FFabListingDetail.
	 *
	 * OnComplete is invoked exactly once, on the game thread, while the module runs. A request still
	 * in flight when the module shuts down is cancelled without one.
	 */
	void GetListingDetail(const FString& ListingUid, FFabListingDetailDelegate OnComplete);

	/**
	 * Searches the signed-in user's Fab library, across every format they own.
	 *
	 * Requires a signed-in account, and signs in first if nothing is - unlike the two catalog
	 * routes, there is no anonymous view of someone's library.
	 *
	 * Results are eventually consistent: the route kicks off a resync as it answers, so a purchase
	 * made moments ago may not appear on the first call.
	 *
	 * OnComplete is invoked exactly once, on the game thread, while the module runs. A call still
	 * waiting on the sign-in or on Fab when the module shuts down is dropped without one.
	 */
	void SearchLibrary(const FFabOwnedListingFilter& Filter, FFabOwnedListingDelegate OnComplete);

	/**
	 * Resolves one format of a listing to what an install fetches.
	 *
	 * Requires a signed-in account that may download the format, and signs in first if nothing is.
	 * For the Unreal format the request also names the platform this editor runs on, because that
	 * format builds per platform as well as per engine version.
	 *
	 * The urls in the result are signed and expire within minutes, so resolve immediately before
	 * installing rather than ahead of time.
	 *
	 * OnComplete is invoked exactly once, on the game thread, while the module runs. A call still
	 * waiting on the sign-in or on Fab when the module shuts down is dropped without one.
	 */
	void GetDownloadInfo(const FFabDownloadInfoRequest& Request, FFabDownloadInfoDelegate OnComplete);

private:
	/** Response body, HTTP status, and a message already phrased for a user. */
	using FResponseHandler = TFunction<void(bool /*bOk*/, const FString& /*Body*/, int32 /*StatusCode*/, const FString& /*Error*/)>;

	/** Which try of a request this is. A request gets at most one retry, of one kind. */
	enum class ERequestAttempt : uint8
	{
		First,

		/** After a 401 on a route that needs sign-in: the token is read again, in case EOS renewed it. */
		RetryWithFreshToken,

		/** After a 401 on a route that answers anonymously: the token Fab refused is left off. */
		RetryAnonymous,
	};

	/**
	 * Issues a GET, bearing a freshly copied auth token when one is available.
	 *
	 * The token is copied per request rather than cached: it lives 120 minutes, so a cached one goes
	 * stale inside a single editor session. The EOS token goes to https urls only; a CustomAuthToken
	 * goes wherever the configured host is. OnDone runs exactly once, including for a request that
	 * fails to start.
	 *
	 * @param bRequireAuth fails without issuing the request when there is no token to send - nothing
	 *        is signed in, or the url is not https and no CustomAuthToken is set. False sends the
	 *        request anonymously instead, which the catalog routes accept; the Authorization header
	 *        is then omitted entirely rather than sent empty, because these routes answer a
	 *        malformed bearer with a 401 where they would have answered no bearer at all.
	 * @param Attempt First for every caller. The retry values are this function's own, for its one
	 *        retry after a 401.
	 */
	void SendRequest(const FString& Url, bool bRequireAuth, FResponseHandler OnDone, ERequestAttempt Attempt = ERequestAttempt::First);

	/**
	 * Signs in if needed, then issues an authenticated GET. OnDone reports a failed sign-in too.
	 *
	 * Skips the sign-in when a CustomAuthToken is set, since that token is sent in place of the EOS
	 * session's.
	 */
	void SendSignedInRequest(const FString& Url, FResponseHandler OnDone);

	/**
	 * Turns a non-2xx response into a message worth showing.
	 *
	 * Tells the caller to sign in only when signing in could help: an anonymous 401. A 404 offers
	 * both the feature gate and a genuine miss, followed by the server's message when there is one.
	 */
	static FString DescribeFailure(int32 StatusCode, const FString& Body, bool bWasAuthenticated);

	/** Base url for the configured environment, without a trailing slash; the live origin in Prod. Empty when unset. */
	static FString GetApiHost();

	/** Windows, Mac or Linux, as download-info names the platform. */
	static FString GetPlatformName();

	/** Issued and not yet completed, so that the destructor can cancel them. Game thread only. */
	TArray<TSharedRef<IHttpRequest>> InFlightRequests;
};
