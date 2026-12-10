// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections;
using System.Collections.Generic;

namespace EpicGames.UHT.Utils
{
	/// <summary>
	/// Implementation of a value list where the first element is stored without an allocation
	/// </summary>
	/// <typeparam name="TValue">Type of the values</typeparam>
	public struct UhtValueFastList<TValue> : IEnumerable<TValue>, IReadOnlyList<TValue>, IList<TValue>
	{
		// NOTE: When copied by value, _first will get copied but _overflow will be shared.  
		// This is intentional.  We don't want a deep copy of the _overflow since it shouldn't
		// be getting modified by someone other than the owner.
		private bool _hasFirst;
		private TValue _first; 
		private List<TValue>? _overflow;

		/// <inheritdoc/>
		public readonly int Count => _hasFirst ? 1 + (_overflow != null ? _overflow.Count : 0) : 0;

		/// <inheritdoc/>
		public readonly bool IsReadOnly => false;

		/// <summary>
		/// Index elements in the collection
		/// </summary>
		/// <param name="index">Index of the element</param>
		/// <returns>Item being indexed</returns>
		public TValue this[int index]
		{
			readonly get
			{
				if ((uint)index >= (uint)Count)
				{
					throw new IndexOutOfRangeException();
				}
				return index == 0 ? _first : _overflow![index - 1];
			}
			set
			{
				if ((uint)index >= (uint)Count)
				{
					throw new IndexOutOfRangeException();
				}
				if (index == 0)
				{
					_first = value;
				}
				else
				{
					_overflow![index - 1] = value;
				}
			}
		}

		/// <inheritdoc/>
		public readonly IEnumerator<TValue> GetEnumerator()
		{
			if (_hasFirst)
			{
				yield return _first;
				if (_overflow != null)
				{
					foreach (TValue value in _overflow)
					{
						yield return value;
					}
				}
			}
		}

		/// <inheritdoc/>
		readonly IEnumerator IEnumerable.GetEnumerator()
		{
			return GetEnumerator();
		}

		/// <inheritdoc/>
		public void Add(TValue value)
		{
			if (_hasFirst)
			{
				_overflow ??= [];
				_overflow.Add(value);
			}
			else
			{
				_first = value;
				_hasFirst = true;
			}
		}

		/// <inheritdoc/>
		public readonly int IndexOf(TValue item)
		{
			if (_hasFirst)
			{
				if (EqualityComparer<TValue>.Default.Equals(_first, item))
				{
					return 0;
				}
				if (_overflow != null)
				{
					int index = _overflow.IndexOf(item);
					return index >= 0 ? index + 1 : -1;
				}
			}
			return -1;
		}

		/// <inheritdoc/>
		public void Insert(int index, TValue item)
		{
			throw new NotImplementedException();
		}

		/// <inheritdoc/>
		public bool Remove(TValue item)
		{
			throw new NotImplementedException();
		}

		/// <inheritdoc/>
		public void RemoveAt(int index)
		{
			throw new NotImplementedException();
		}

		/// <inheritdoc/>
		public void Clear()
		{
			_hasFirst = false;
			_overflow = null;
		}

		/// <inheritdoc/>
		public readonly bool Contains(TValue item)
		{
			return IndexOf(item) >= 0;
		}

		/// <inheritdoc/>
		public readonly void CopyTo(TValue[] array, int arrayIndex)
		{
			ArgumentNullException.ThrowIfNull(array);
			if (array.Rank != 1)
			{
				throw new ArgumentException("Can't copy of an array that isn't of rank 1");
			}
			if (arrayIndex < 0)
			{
				throw new ArgumentException("Array index can't be less than zero");
			}
			if (array.Length - arrayIndex < Count)
			{
				throw new ArgumentException("Not enough room in array to contain all elements");
			}
			if (_hasFirst)
			{
				array[arrayIndex] = _first;
				_overflow?.CopyTo(array, arrayIndex + 1);
			}
		}
	}
}
