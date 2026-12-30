#pragma once

// Writes an encoded picture to a file. A save that fails leaves the picture that was there.
// It needs no OpenCV, so test/test_image_output.cpp runs it where there is none.

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>
#include <vector>

#ifndef _WIN32
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>
#if defined(__APPLE__)
#include <copyfile.h>
#elif defined(__linux__)
#include <sys/xattr.h>
#endif
#endif

namespace fs = std::filesystem;

static bool opencv_new_file(const fs::path& path, const std::vector<unsigned char>& bytes) {
   std::ofstream file(path, std::ios::binary);
   file.write((const char*)bytes.data(), (std::streamsize)bytes.size());
   // a small picture is still in the stream's buffer: a disk that is full says so here
   file.close();
   return !file.fail();
}

// Writes over a file that is there without emptying it first: the room a longer picture needs
// is taken before any of the old one is written over, so a disk that fills leaves the old
// picture as it was. It stays the same file, with its links and permissions. A file system
// that writes a changed block elsewhere (APFS, Btrfs, ZFS) can still run out part way
static bool opencv_overwrite_file(const fs::path& path, const std::vector<unsigned char>& bytes) {
   std::error_code error;
   const std::uintmax_t old_size = fs::file_size(path, error);
   std::fstream file;
   if(!error) {
      file.open(path, std::ios::in | std::ios::out | std::ios::binary);
   }
   // one that cannot be read cannot be opened without emptying it
   if(!file.is_open()) {
      return opencv_new_file(path, bytes);
   }

   const char* data = (const char*)bytes.data();
   const std::uintmax_t size = bytes.size();
   if(size > old_size) {
      file.seekp((std::streamoff)old_size);
      file.write(data + old_size, (std::streamsize)(size - old_size));
      file.flush();
      if(file.fail()) {
         file.close();
         fs::resize_file(path, old_size, error);
         return false;
      }
   }

   file.seekp(0);
   file.write(data, (std::streamsize)std::min(size, old_size));
   file.close();
   if(file.fail()) {
      return false;
   }
   if(size < old_size) {
      fs::resize_file(path, size, error);
      return !error;
   }
   return true;
}

#ifndef _WIN32
// DONE: the new picture is in place. FAILED: it could not be written, and the old one is as
// it was. IN_PLACE: a second file in place of the old one would change more than its bytes
enum class OpenCvSwap { DONE, FAILED, IN_PLACE };

static bool opencv_write_all(int fd, const std::vector<unsigned char>& bytes) {
   size_t done = 0;
   while(done < bytes.size()) {
      const ssize_t written = write(fd, bytes.data() + done, bytes.size() - done);
      if(written < 0 && errno == EINTR) {
         continue;
      }
      if(written <= 0) {
         return false;
      }
      done += (size_t)written;
   }
   // a network or quota file system may say only now that there was no room
   return fsync(fd) == 0 || errno == EINVAL;
}

// the access list and the extended attributes of the old file; false if one of them is lost
static bool opencv_copy_attributes(const char* from, const char* to) {
#if defined(__APPLE__)
   return copyfile(from, to, nullptr, COPYFILE_ACL | COPYFILE_XATTR) == 0;
#elif defined(__linux__)
   const ssize_t length = listxattr(from, nullptr, 0);
   if(length <= 0) {
      return length == 0 || errno == ENOTSUP;
   }
   std::vector<char> names((size_t)length);
   const ssize_t listed = listxattr(from, names.data(), names.size());
   if(listed < 0) {
      return false;
   }
   for(const char* name = names.data(); name < names.data() + listed; name += strlen(name) + 1) {
      const ssize_t size = getxattr(from, name, nullptr, 0);
      std::vector<char> value(size > 0 ? (size_t)size : 0);
      const bool copied = size >= 0 && getxattr(from, name, value.data(), value.size()) == size &&
         setxattr(to, name, value.data(), value.size(), 0) == 0;
      // a security label is the system's to give a new file
      if(!copied && strncmp(name, "security.", 9) != 0) {
         return false;
      }
   }
   return true;
#else
   (void)from;
   (void)to;
   return true;
#endif
}

// Writes the picture to a new file in the same folder and renames it over the old one, so
// that the old one is whole until the new one is. This holds on a file system that writes a
// changed block elsewhere too, where writing in place can run out of room part way
static OpenCvSwap opencv_swap_file(const fs::path& path, const std::vector<unsigned char>& bytes) {
   // the file a link names is the one replaced, and the link stays
   std::error_code error;
   const fs::path target = fs::canonical(path, error);
   struct stat old_stat;
   if(error || stat(target.c_str(), &old_stat) != 0 || !S_ISREG(old_stat.st_mode)) {
      return OpenCvSwap::IN_PLACE;
   }
   // another name of the file would keep the old picture, another owner would be lost, and
   // a file that may not be written stays refused
   if(old_stat.st_nlink > 1 || old_stat.st_uid != geteuid() || access(target.c_str(), W_OK) != 0) {
      return OpenCvSwap::IN_PLACE;
   }

   std::string name = (target.parent_path() / ".objk-image-XXXXXX").string();
   const int fd = mkstemp(name.data());
   if(fd < 0) {
      // a folder that takes no new file can still hold one that is written
      return errno == ENOSPC || errno == EDQUOT ? OpenCvSwap::FAILED : OpenCvSwap::IN_PLACE;
   }

   bool written = opencv_write_all(fd, bytes);
   // the group, then the attributes, then the mode: a change of group clears bits of the mode
   struct stat new_stat;
   const bool kept = written && fstat(fd, &new_stat) == 0 &&
      (new_stat.st_gid == old_stat.st_gid || fchown(fd, (uid_t)-1, old_stat.st_gid) == 0) &&
      opencv_copy_attributes(target.c_str(), name.c_str()) &&
      fchmod(fd, old_stat.st_mode & 07777) == 0;
   written = close(fd) == 0 && written;

   // (a file that is a mount point of its own cannot be renamed over)
   if(written && kept && rename(name.c_str(), target.c_str()) == 0) {
      return OpenCvSwap::DONE;
   }
   unlink(name.c_str());
   return written ? OpenCvSwap::IN_PLACE : OpenCvSwap::FAILED;
}
#endif

// Replaces the bytes of a file that is there. On Windows it is written in place; elsewhere a
// second file takes its place where that changes nothing else about it
static bool opencv_replace_file(const fs::path& path, const std::vector<unsigned char>& bytes) {
#ifndef _WIN32
   const OpenCvSwap swapped = opencv_swap_file(path, bytes);
   if(swapped != OpenCvSwap::IN_PLACE) {
      return swapped == OpenCvSwap::DONE;
   }
#endif
   return opencv_overwrite_file(path, bytes);
}
