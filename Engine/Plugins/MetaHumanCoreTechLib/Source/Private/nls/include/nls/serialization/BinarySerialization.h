// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include <carbon/Common.h>
#include <nls/math/Math.h>

#include <stdio.h>
#include <string>

CARBON_NAMESPACE_BEGIN(TITAN_NAMESPACE::io)

template <typename T>
inline bool ToBinaryFile(FILE* pFile, const T& value, typename std::enable_if<std::is_arithmetic<T>::value, int>::type = 0)
{
    return (fwrite(&value, sizeof(T), 1, pFile) == 1);
}

template <typename T>
inline bool ToBinaryFile(FILE* pFile, const T& str, typename std::enable_if<std::is_same<T, std::string>::value, int>::type = 0)
{
    bool success = true;
    success &= ToBinaryFile<uint32_t>(pFile, (uint32_t)str.size());
    success &= (fwrite(str.data(), 1, str.size(), pFile) == str.size());
    return success;
}

//! Serializes a column-major matrix to binary format
template <class T, int R, int C>
bool ToBinaryFile(FILE* pFile, const Eigen::Matrix<T, R, C>& mat)
{
    bool success = true;
    int r = static_cast<int>(mat.rows());
    int c = static_cast<int>(mat.cols());
    success &= (fwrite(&r, sizeof(r), 1, pFile) == 1);
    success &= (fwrite(&c, sizeof(c), 1, pFile) == 1);
    if (mat.size() > 0)
    {
        success &= (fwrite(mat.data(), sizeof(T) * r * c, 1, pFile) == 1);
    }
    return success;
}

template <typename S, typename T>
inline bool ToBinaryFile(FILE* pFile, const std::map<S,T>& values);

template <typename T>
inline bool ToBinaryFile(FILE* pFile, const std::vector<T>& values, typename std::enable_if<std::is_arithmetic<T>::value, int>::type = 0)
{
    if (!ToBinaryFile<uint64_t>(pFile, (uint64_t)values.size())) return false;
    size_t itemsWritten= fwrite(values.data(), sizeof(T), values.size(), pFile);
    return (itemsWritten == values.size());
}

template <typename T>
bool ToBinaryFile(FILE* pFile, const std::vector<T>& values, typename std::enable_if<!std::is_arithmetic<T>::value, int>::type = 0)
{
    if (!ToBinaryFile<uint64_t>(pFile, (uint64_t)values.size())) return false;
    for (size_t i = 0;  i < values.size(); ++i)
    {
        if (!ToBinaryFile(pFile, values[i])) return false;
    }
    return true;
}

template <typename S, typename T>
inline bool ToBinaryFile(FILE* pFile, const std::map<S,T>& values)
{
    if (!ToBinaryFile<uint32_t>(pFile, (uint32_t)values.size())) return false;
    for (const auto&[key, value] : values)
    {
        if (!ToBinaryFile(pFile, key)) return false;
        if (!ToBinaryFile(pFile, value)) return false;
    }
    return true;
}

template <typename T>
inline bool FromBinaryFile(FILE* pFile, T& value, typename std::enable_if<std::is_arithmetic<T>::value, int>::type = 0)
{
    return (fread(&value, sizeof(T), 1, pFile) == 1);
}

template <typename T>
bool FromBinaryFile(FILE* pFile, T& str, typename std::enable_if<std::is_same<T, std::string>::value, int>::type = 0)
{
    uint32_t size = 0;
    if (!FromBinaryFile<uint32_t>(pFile, size)) return false;
    str.resize(size);
    return (fread(str.data(), 1, size, pFile) == (size_t)size);
}

//! Deserializes a column-major matrix from binary format
template <class T, int R, int C>
bool FromBinaryFile(FILE* pFile, Eigen::Matrix<T, R, C>& mat)
{
    bool success = true;
    int r = 0;
    int c = 0;
    success &= (fread(&r, sizeof(r), 1, pFile) == 1);
    success &= (fread(&c, sizeof(c), 1, pFile) == 1);
    if constexpr (R >= 0)
    {
        if (r != R) { return false; }
    }
    if constexpr (C >= 0)
    {
        if (c != C) { return false; }
    }
    mat.resize(r, c);
    if (mat.size() > 0)
    {
        success &= (fread(mat.data(), sizeof(T) * r * c, 1, pFile) == 1);
    }
    return success;
}

template <typename S, typename T>
inline bool FromBinaryFile(FILE* pFile, std::map<S,T>& values);

template <typename T>
inline bool FromBinaryFile(FILE* pFile, std::vector<T>& values, typename std::enable_if<std::is_arithmetic<T>::value, int>::type = 0)
{
    uint64_t size{};
    if (!FromBinaryFile<uint64_t>(pFile, size)) return false;
    values.resize(size);
    return (fread(values.data(), sizeof(T), values.size(), pFile) == values.size());
}

template <typename T>
bool FromBinaryFile(FILE* pFile, std::vector<T>& values, typename std::enable_if<!std::is_arithmetic<T>::value, int>::type = 0)
{
    uint64_t size{};
    if (!FromBinaryFile<uint64_t>(pFile, size)) return false;
    values.resize(size);
    for (size_t i = 0;  i < values.size(); ++i)
    {
        if (!FromBinaryFile(pFile, values[i])) return false;
    }
    return true;
}

template <typename S, typename T>
inline bool FromBinaryFile(FILE* pFile, std::map<S,T>& values)
{
    values.clear();
    uint32_t size;
    if (!FromBinaryFile<uint32_t>(pFile, size)) return false;
    for (uint32_t i = 0; i < size; ++i)
    {
        S key;
        T value;
        if (!FromBinaryFile(pFile, key)) return false;
        if (!FromBinaryFile(pFile, value)) return false;
        values.emplace(std::make_pair(std::move(key), std::move(value)));
    }
    return true;
}


//! utility to read and check for a value, and revert in case the value is not valid
template <typename T>
inline bool ReadAndCheckOrRevertFromBinaryFile(FILE* pFile, const T& expected)
{
    T value{};
    size_t itemsRead = fread(&value, sizeof(T), 1, pFile);
    if (itemsRead != 1)
    {
        return false;
    }
    if (value != expected)
    {
        fseek(pFile, -(int)sizeof(T), SEEK_CUR);
        return false;
    }
    return true;
}

CARBON_NAMESPACE_END(TITAN_NAMESPACE::io)
