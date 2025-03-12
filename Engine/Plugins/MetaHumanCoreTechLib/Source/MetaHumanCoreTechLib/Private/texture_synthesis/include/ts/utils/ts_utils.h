// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include <carbon/Math.h>
#include <carbon/utils/Timer.h>
#include <carbon/io/NpyFileFormat.h>
#include <carbon/utils/TaskThreadPool.h>
#include <ts/model_data_provider_interface.h>
#include <ts/utils/cached_data_provider.h>
#include <Eigen/Dense>

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

CARBON_NAMESPACE_BEGIN(TITAN_NAMESPACE::ts)

namespace detail {
    // default lock policy for load_npy_model_data
    struct load_npy_model_data_no_concurrency_policy {

        using lock_t = void*;
        static lock_t lock_shared() {
            return {};
        }
        static lock_t lock_unique() {
            return {};
        }

        static void raise_critical_error() {
        }

        static bool critical_error_signal_set() {
            return false;
        }
    };

    template <typename T>
    Eigen::Map<const Eigen::Matrix<T, -1, -1, Eigen::RowMajor>> ModelDataToEigenMap(const Model_Data& model_data)
    {
        const T* data = model_data.data<T>();
        size_t n_rows = model_data.rows();
        size_t n_cols = model_data.cols();
        const Eigen::Map<const Eigen::Matrix<T, -1, -1, Eigen::RowMajor>> data_map(data, n_rows, n_cols);
        return data_map;
    }

    Eigen::Matrix<Eigen::Vector3f, Eigen::Dynamic, Eigen::Dynamic, Eigen::RowMajor> ResizeImage(const Eigen::Matrix<Eigen::Vector3f, Eigen::Dynamic, Eigen::Dynamic, Eigen::RowMajor>& image, const int new_size, const Eigen::Vector3f& offset = Eigen::Vector3f::Zero(), TaskThreadPool* threadPool = nullptr);
    Eigen::Matrix<Eigen::Vector3f, Eigen::Dynamic, Eigen::Dynamic, Eigen::RowMajor> ModelDataToImageType(const Model_Data& model_data);
    Eigen::Matrix<Eigen::Vector3f, Eigen::Dynamic, Eigen::Dynamic, Eigen::RowMajor> uint8_to_fp(const uint8_t* imageData, int resolution);
    Eigen::Matrix<Eigen::Vector3f, Eigen::Dynamic, Eigen::Dynamic, Eigen::RowMajor> uint8_to_fp(const Eigen::Matrix<Eigen::Vector3<uint8_t>, Eigen::Dynamic, Eigen::Dynamic, Eigen::RowMajor>& in);
    Eigen::Map<const Eigen::Matrix<Eigen::Vector3f, Eigen::Dynamic, Eigen::Dynamic, Eigen::RowMajor>> reshape_square_hwc2hwc(Eigen::Ref<const Eigen::VectorXf> src);
    Eigen::Matrix<Eigen::Vector3f, Eigen::Dynamic, Eigen::Dynamic, Eigen::RowMajor> uint16_to_fp_reshape_square_hwc2hwc(Eigen::Ref<const Eigen::VectorX<std::uint16_t>> in, TaskThreadPool* threadPool = nullptr);
    Eigen::Matrix<Eigen::Vector3f, Eigen::Dynamic, Eigen::Dynamic, Eigen::RowMajor> uint8_to_fp_reshape_square_hwc2hwc(Eigen::Ref<const Eigen::VectorX<std::uint8_t>> in, TaskThreadPool* threadPool = nullptr);
    void uint16_to_fp_reshape_square_hwc2hwc(Eigen::Ref<const Eigen::VectorX<std::uint16_t>> in, Eigen::Matrix<Eigen::Vector3f, Eigen::Dynamic, Eigen::Dynamic, Eigen::RowMajor>& out, TaskThreadPool* threadPool = nullptr);
    void uint8_to_fp_reshape_square_hwc2hwc(Eigen::Ref<const Eigen::VectorX<std::uint8_t>> in, Eigen::Matrix<Eigen::Vector3f, Eigen::Dynamic, Eigen::Dynamic, Eigen::RowMajor>& out, TaskThreadPool* threadPool = nullptr);
    Eigen::Matrix<Eigen::Vector3f, Eigen::Dynamic, Eigen::Dynamic, Eigen::RowMajor> normalize_normal_map(const Eigen::Matrix<Eigen::Vector3f, Eigen::Dynamic, Eigen::Dynamic, Eigen::RowMajor>& normal_map);
}

//
// load npy model data and allocate a Model_Data instance for it
//
// If the data is loaded as cached the result might not be available immediately and it is the caller's responsibility to
// check (and potentially wait) for the data to be available by checking ts::Model_Data::is_available()
//
// ConcurrencyPolicy is a policy that dictates how locking and error signals are handled and is a choice left to the implementor
// (of IModel_Data_Provider for example).
//
// ERROR HANDLING
//  * Any file open or load issue is considered "critical" but what this means is delegated to the ConcurrencyPolicy implementation
//  * No exceptions are thrown, but an empty Model_Data instance is returned on error
//
// key is a hash value or Model_Data::nullkey if the data should NOT be cached
//
template<typename T = float, typename ConcurrencyPolicy = detail::load_npy_model_data_no_concurrency_policy>
inline CachedModelData load_npy_model_data(const std::string& npy_path, CachedModelData::key_t key = CachedModelData::nullkey)
{
    if (!std::filesystem::exists(npy_path)) {
        CARBON_CRITICAL("ERROR: Model file doesn't exist: " + npy_path);
    }

    FILE* pFile = nullptr;

#ifdef _MSC_VER
    if (fopen_s(&pFile, npy_path.c_str(), "rb") == 0 && pFile != nullptr) {
#else
    pFile = fopen(npy_path.c_str(), "rb");
    if (pFile) {
#endif

        TITAN_NAMESPACE::npy::NPYHeader header;
        TITAN_NAMESPACE::npy::LoadNPYRawHeader(pFile, header);

        const std::vector<int>& shape = header.m_shape;

        if (shape.size() > 2) {
            ConcurrencyPolicy::raise_critical_error();
            fclose(pFile);
            CARBON_CRITICAL("Only 1D and 2D arrays are supported.");
        }

        int n_rows = static_cast<int>(shape[0]);
        int n_cols = 1;
        if (shape.size() == 2) {
            n_cols = static_cast<int>(shape[1]);
        }
        if (sizeof(T) != header.DataTypeSize())
        {
            ConcurrencyPolicy::raise_critical_error();
            fclose(pFile);
            std::cout << "sizeof(T) = " << sizeof(T) << "  header.DataTypeSize() = " << header.DataTypeSize() << std::endl;
            CARBON_CRITICAL("Mismatching type.");
        }

        static_assert(std::is_same<T, float>::value || std::is_same<T, uint16_t>::value || std::is_same<T, uint8_t>::value, "Matrix element type not implemented!");

        ts::CachedModelData result;
        if (key != CachedModelData::nullkey)
        {
            auto lock = ConcurrencyPolicy::lock_unique();
            (void)lock;
            // check that this hasn't been cached by another thread in the meantime
            result = CachedModelData::get_cached(key);
            if (!result) {
                result = CachedModelData::allocate_cached(key, n_cols, n_rows, sizeof(T), 1);
            }
            else {
                // another thread is loading the data so we'll just close the file and return
                // NOTE: the caller must wait for the data to become available before use by checking Model_Data.is_available()
                fclose(pFile);
                return result;
            }
        }
        else {
            auto lock = ConcurrencyPolicy::lock_unique();
            (void)lock;
            result = CachedModelData::allocate(n_cols, n_rows, sizeof(T), 1);
        }

//         if (character_id >= 0)
//         {
//             // seek to the row corresponding to the character id
// #ifdef _MSC_VER
//             if (_fseeki64(pFile, (uint64_t)character_id * n_cols * sizeof(T), SEEK_CUR)) {
// #elif defined(__APPLE__)
//             static_assert(sizeof(off_t)==sizeof(uint64_t), "not enough bits to seek in large NPY files with");
//             if (fseeko(pFile, (uint64_t)character_id * n_cols * sizeof(T), SEEK_CUR)) {
// #else
//             static_assert(sizeof(off_t)==sizeof(uint64_t), "not enough bits to seek in large NPY files with");
//             if (fseeko64(pFile, (uint64_t)character_id * n_cols * sizeof(T), SEEK_CUR)) {
// #endif
//                 ConcurrencyPolicy::raise_critical_error();
//                 fclose(pFile);
//                 CARBON_CRITICAL("Failure to read NPY data");
//             }
//         }

        if(fread(result.data<void*>(), 1, result.allocation_size(), pFile) != result.allocation_size()) {
            // wether this is a eof or an actual error matters less at this point, we need to signal that the read has failed regardless
            ConcurrencyPolicy::raise_critical_error();
            fclose(pFile);
            CARBON_CRITICAL("Failure to read NPY data");
        }

        // this ignores nullkey entries
        result.make_available();

        fclose(pFile);
        return result;

// This helps with code parsing
#ifdef _MSC_VER
    }
#else
    }
#endif

    // file not found or can't be opened; treat as critical
    ConcurrencyPolicy::raise_critical_error();
    CARBON_CRITICAL("Failure to read NPY data");
}

template<class T, int vec_size>
std::string vector_to_str(const Eigen::Vector<T, vec_size>& vec, const bool reverse = false)
{
    std::string result;

    if (reverse) {
        result += std::to_string(vec(vec_size - 1));
        for (int i = vec_size - 2; i >= 0; --i)
            result += ", " + std::to_string(vec[i]);
    } else {
        result += std::to_string(vec(0));
        for (int i = 1; i < vec_size; ++i)
            result += ", " + std::to_string(vec[i]);
    }
    return result;
}

CARBON_NAMESPACE_END(TITAN_NAMESPACE::ts)
