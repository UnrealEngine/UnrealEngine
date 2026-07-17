// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using EpicGames.UHT.Types;

namespace EpicGames.UHT.Utils
{
	/// <summary>
	/// Interface to link objects together in generated code by initialization expressions such as
	/// address-of or initializing encoded pointers for runtime linking
	/// </summary>
	public interface IUhtObjectLinker
	{
		/// <summary>
		/// Used by code generation to determine how a reference should be linked, i.e. by direct pointer or by encoded pointer requiring runtime fix up.
		/// </summary>
		/// <param name="obj"></param>
		/// <returns>True if the object should be linked as a cross-module reference</returns>
		public bool IsCrossModuleRef(UhtObject obj);

		/// <summary>
		/// 
		/// </summary>
		/// <param name="obj"></param>
		/// <returns></returns>
		public int GetModuleIndex(UhtModule obj);

		/// <summary>
		/// 
		/// </summary>
		/// <param name="obj"></param>
		/// <returns></returns>
		public int GetObjectIndex(UhtObject obj);
	}
}
