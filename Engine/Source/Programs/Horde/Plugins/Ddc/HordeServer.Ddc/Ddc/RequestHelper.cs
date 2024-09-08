// Copyright Epic Games, Inc. All Rights Reserved.

using System.Security.Claims;
using EpicGames.Horde.Acls;
using EpicGames.Horde.Storage;
using HordeServer.Storage;
using Microsoft.AspNetCore.Http;
using Microsoft.AspNetCore.Mvc;
using Microsoft.Extensions.Options;

namespace HordeServer.Ddc
{
	class RequestHelper : IRequestHelper
	{
		readonly IStorageNamespaceFactory _storageNamespaceFactory;
		readonly StorageConfig _storageConfig;

		public RequestHelper(IStorageNamespaceFactory storageNamespaceFactory, IOptionsSnapshot<StorageConfig> storageConfig)
		{
			_storageNamespaceFactory = storageNamespaceFactory;
			_storageConfig = storageConfig.Value;
		}

		public Task<ActionResult?> HasAccessForGlobalOperationsAsync(ClaimsPrincipal user, AclAction[] aclActions)
		{
			throw new System.NotImplementedException();
		}

		public Task<ActionResult?> HasAccessToNamespaceAsync(ClaimsPrincipal user, HttpRequest request, NamespaceId ns, AclAction[] aclActions)
		{
			IStorageNamespace? storageNamespace = _storageNamespaceFactory.TryGetNamespace(ns);
			if (storageNamespace == null)
			{
				return Task.FromResult<ActionResult?>(new ForbidResult());
			}
			if (!_storageConfig.TryGetNamespace(ns, out NamespaceConfig? namespaceConfig) || aclActions.Any(x => !namespaceConfig.Authorize(x, user)))
			{
				return Task.FromResult<ActionResult?>(new ForbidResult());
			}
			return Task.FromResult<ActionResult?>(null);
		}
	}
}
