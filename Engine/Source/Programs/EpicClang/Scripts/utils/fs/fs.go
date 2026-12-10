// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Package fs holds the small filesystem helpers shared by the EpicClang
// command-line tools.
package fs

import (
	"fmt"
	"io"
	"os"
	"path/filepath"
)

// IsFile reports whether a file (not a directory) exists at path.
func IsFile(path string) bool {
	info, err := os.Stat(path)
	if err != nil {
		return false
	}
	return !info.IsDir()
}

// IsDir reports whether a directory exists at path.
func IsDir(path string) bool {
	info, err := os.Stat(path)
	if err != nil {
		return false
	}
	return info.IsDir()
}

// Mkdir creates a directory at path, including any missing parents, if it does
// not already exist.
func Mkdir(path string) error {
	if !IsDir(path) {
		if err := os.MkdirAll(path, 0777); err != nil {
			return fmt.Errorf("failed to create directory at '%v'\n%w", path, err)
		}
	}
	return nil
}

// CopyFile copies the file from src to dst, creating any necessary directories
// for the target file. An existing file at dst is replaced.
func CopyFile(dst, src string) error {
	err := func() error {
		if !IsFile(src) {
			return fmt.Errorf("'%v' is not a file", src)
		}
		dstDir := filepath.Dir(dst)
		if !IsDir(dstDir) {
			if err := Mkdir(dstDir); err != nil {
				return err
			}
		}
		srcFile, err := os.Open(src)
		if err != nil {
			return err
		}
		defer srcFile.Close()

		info, err := srcFile.Stat()
		if err != nil {
			return err
		}

		dstFile, err := os.OpenFile(dst, os.O_CREATE|os.O_TRUNC|os.O_WRONLY, 0666|info.Mode()&0777)
		if err != nil {
			return err
		}
		defer dstFile.Close()

		_, err = io.Copy(dstFile, srcFile)
		return err
	}()
	if err != nil {
		return fmt.Errorf("failed to copy file from '%v' to '%v':\n%w", src, dst, err)
	}
	return nil
}

// CopyDir copies the directory and all its content from src to dst. Content is
// added to the target directory if it already exists.
func CopyDir(dst, src string) error {
	if !IsDir(src) {
		return fmt.Errorf("'%v' is not a directory", src)
	}
	if IsFile(dst) {
		return fmt.Errorf("'%v' is a file", dst)
	}

	if err := Mkdir(dst); err != nil {
		return err
	}

	return filepath.Walk(src, func(path string, info os.FileInfo, err error) error {
		if err != nil {
			return err
		}
		rel, err := filepath.Rel(src, path)
		if err != nil {
			return err
		}
		if !info.IsDir() {
			if err := CopyFile(filepath.Join(dst, rel), path); err != nil {
				return err
			}
		}
		return nil
	})
}
