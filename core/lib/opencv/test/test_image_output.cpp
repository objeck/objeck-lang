// A save over a picture that fails leaves the picture that was there (image_output.h).
// No OpenCV: g++ -std=c++23 -Wall -Wextra core/lib/opencv/test/test_image_output.cpp
//
// The failing disk is a limit on the size of a file. Writes past it fail as writes to a full
// disk do, at an offset inside the old file too, which is what a file system that writes a
// changed block elsewhere (APFS, Btrfs, ZFS) does. A file emptied first, or written over in
// place, is damaged by it.

#include "../image_output.h"

#include <cstdio>
#include <iterator>

#ifndef _WIN32
#include <csignal>
#include <sys/resource.h>
#endif

static int failures = 0;

static void check(bool ok, const char* what) {
   if(!ok) {
      printf("FAIL: %s\n", what);
      ++failures;
   }
}

static std::vector<unsigned char> picture(size_t size, unsigned char seed) {
   std::vector<unsigned char> bytes(size);
   for(size_t i = 0; i < size; ++i) {
      bytes[i] = (unsigned char)(seed + i * 7);
   }
   return bytes;
}

static std::vector<unsigned char> contents(const fs::path& path) {
   std::ifstream file(path, std::ios::binary);
   return std::vector<unsigned char>((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
}

#ifndef _WIN32
static size_t entries(const fs::path& folder) {
   size_t count = 0;
   for(const fs::directory_entry& entry : fs::directory_iterator(folder)) {
      (void)entry;
      ++count;
   }
   return count;
}
#endif

int main() {
   const fs::path folder = fs::temp_directory_path() / "objk_test_image_output";
   std::error_code error;
   fs::remove_all(folder, error);
   fs::create_directories(folder);
   const fs::path target = folder / "picture.png";

   const std::vector<unsigned char> small = picture(1000, 1);
   const std::vector<unsigned char> large = picture(8000, 2);
   const std::vector<unsigned char> middle = picture(4000, 3);

   check(opencv_new_file(target, small) && contents(target) == small, "a new file");
   check(opencv_replace_file(target, large) && contents(target) == large, "a longer picture over a shorter one");
   check(opencv_replace_file(target, small) && contents(target) == small, "a shorter picture over a longer one");

#ifndef _WIN32
   // a write past the limit fails as EFBIG instead of ending the process
   signal(SIGXFSZ, SIG_IGN);
   struct rlimit unlimited;
   check(getrlimit(RLIMIT_FSIZE, &unlimited) == 0, "getrlimit");
   struct rlimit limited = unlimited;
   limited.rlim_cur = 2000;

   // longer than the old one, and shorter than it: neither fits under the limit
   check(opencv_new_file(target, small), "the old picture, short");
   check(setrlimit(RLIMIT_FSIZE, &limited) == 0, "setrlimit");
   bool saved = opencv_replace_file(target, middle);
   setrlimit(RLIMIT_FSIZE, &unlimited);
   check(!saved, "a longer picture with no room is not saved");
   check(contents(target) == small, "a longer picture with no room leaves the old one");

   check(opencv_new_file(target, large), "the old picture, long");
   setrlimit(RLIMIT_FSIZE, &limited);
   saved = opencv_replace_file(target, middle);
   setrlimit(RLIMIT_FSIZE, &unlimited);
   check(!saved, "a shorter picture with no room is not saved");
   check(contents(target) == large, "a shorter picture with no room leaves the old one");
   check(entries(folder) == 1, "a failed save leaves no file of its own");

   // the mode bits stay
   check(chmod(target.c_str(), 0640) == 0, "chmod");
   check(opencv_replace_file(target, small), "a save over a file of mode 0640");
   struct stat info;
   check(stat(target.c_str(), &info) == 0 && (info.st_mode & 07777) == 0640, "the mode is kept");
   check(entries(folder) == 1, "a save leaves no file of its own");

#if defined(__linux__)
   if(setxattr(target.c_str(), "user.objk_test", "kept", 4, 0) == 0) {
      char value[8] = {};
      check(opencv_replace_file(target, middle), "a save over a file with an attribute");
      check(getxattr(target.c_str(), "user.objk_test", value, sizeof(value)) == 4 && memcmp(value, "kept", 4) == 0,
            "the attribute is kept");
   }
#endif

   // a link stays a link, and the file it names has the new picture
   const fs::path link = folder / "link.png";
   fs::create_symlink("picture.png", link);
   check(opencv_replace_file(link, large), "a save through a link");
   check(fs::is_symlink(link) && contents(target) == large, "the link stays and names the new picture");
   fs::remove(link);

   // two names of one file stay one file
   const fs::path second = folder / "second.png";
   fs::create_hard_link(target, second);
   check(opencv_replace_file(target, small), "a save over a file with two names");
   check(contents(second) == small && fs::hard_link_count(target) == 2, "both names have the new picture");
   fs::remove(second);

   // root may write anything: the two that follow cannot fail for it
   if(geteuid() != 0) {
      check(chmod(folder.c_str(), 0500) == 0, "chmod of the folder");
      check(opencv_replace_file(target, middle) && contents(target) == middle, "a save in a folder that takes no new file");
      chmod(folder.c_str(), 0700);

      chmod(target.c_str(), 0400);
      check(!opencv_replace_file(target, large) && contents(target) == middle, "a file that may not be written is not replaced");
      chmod(target.c_str(), 0600);
   }
#endif

   fs::remove_all(folder, error);
   if(failures) {
      printf("%d failures\n", failures);
      return 1;
   }
   printf("image output: all passed\n");
   return 0;
}
