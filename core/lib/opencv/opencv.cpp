#include "opencv.h"
#include "image_input.h"
#include "class_map.h"

namespace fs = std::filesystem;

#include <atomic>
#include <fstream>
#include <map>
#include <memory>
#include <mutex>
#include <thread>

// cv::imread and cv::imwrite take a name in the ANSI code page on Windows, so a name that
// is not ASCII, which here is made UTF-8, names no file. Such a file is read and written by
// its wide name instead
#ifdef _WIN32
static bool opencv_plain_name(const std::wstring& path) {
   for(const wchar_t c : path) {
      if(c > 127) {
         return false;
      }
   }
   return true;
}
#endif

// why a call gives Nil or false: OpenCV's own reason
static void opencv_refused(const std::exception& e) {
   std::wcerr << L"OpenCV: " << e.what() << std::endl;
}

static cv::Mat opencv_read_file(const std::wstring& path) {
#ifdef _WIN32
   if(!opencv_plain_name(path)) {
      std::ifstream file(fs::path(path), std::ios::binary);
      const std::vector<uchar> bytes((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
      return bytes.empty() ? cv::Mat() : cv::imdecode(bytes, cv::IMREAD_COLOR);
   }
#endif
   return cv::imread(UnicodeToBytes(path), cv::IMREAD_COLOR);
}

static bool opencv_new_file(const fs::path& path, const std::vector<uchar>& bytes) {
   std::ofstream file(path, std::ios::binary);
   file.write((const char*)bytes.data(), (std::streamsize)bytes.size());
   // a small picture is still in the stream's buffer: a disk that is full says so here
   file.close();
   return !file.fail();
}

// Writes over a file that is there without emptying it first: the room a longer picture needs
// is taken before any of the old one is written over, so a disk that fills leaves the old
// picture as it was. It stays the same file, with its links and permissions. A file system
// that writes a changed block elsewhere (APFS, Btrfs) can still run out part way
static bool opencv_replace_file(const fs::path& path, const std::vector<uchar>& bytes) {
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

// false when nothing was written; throws, as cv::imwrite does, for an extension that names
// no format
static bool opencv_write_file(const std::wstring& path, const cv::Mat& image) {
#ifdef _WIN32
   const fs::path target(path);
   const bool plain = opencv_plain_name(path);
#else
   const fs::path target(UnicodeToBytes(path));
   const bool plain = true;
#endif
   std::error_code error;
   const bool there = fs::is_regular_file(target, error);
   if(plain && !there) {
      return cv::imwrite(UnicodeToBytes(path), image);
   }

   // the format is the one of the name's last dot, as cv::imwrite takes it
   const std::string name = UnicodeToBytes(path);
   const size_t dot = name.find_last_of('.');
   std::vector<uchar> bytes;
   if(!cv::imencode(dot == std::string::npos ? std::string() : name.substr(dot), image, bytes)) {
      return false;
   }
   return there ? opencv_replace_file(target, bytes) : opencv_new_file(target, bytes);
}

// Batch image loading: decodes and resizes a list of image files on several threads
// into one native buffer. Used by System.ML.Cnn.ImageDataset. The bytes of image i are
// exactly what Image->Load(path), Resize(Size(size, size)) and Bytes() give (BGR,
// size x size x 3), whatever the thread count, because every image is decoded on its
// own with the same calls. The workers touch no VM memory, so a batch can be decoded
// while the VM thread does something else (start now, wait later).
struct BatchJob {
   std::vector<std::wstring> paths;
   int size;
   std::vector<unsigned char> pixels; // paths.size() x size x size x 3
   std::vector<unsigned char> ok;
   std::atomic<size_t> next;
   std::vector<std::thread> workers;
   size_t failed;
   std::mutex join_mutex;             // of two threads that wait, one joins the workers
   std::atomic<bool> joined;
   BatchJob() : size(0), next(0), failed(0), joined(false) {}
};

static std::mutex batch_mutex;
static std::map<size_t, std::shared_ptr<BatchJob> > batch_jobs;
static size_t batch_next_id = 1;

static void batch_decode_one(BatchJob* job, size_t i) {
   try {
      cv::Mat image = opencv_read_file(job->paths[i]);
      if(image.empty()) {
         return;
      }
      if(image.rows != job->size || image.cols != job->size) {
         cv::resize(image, image, cv::Size(job->size, job->size), 0.0, 0.0, cv::INTER_LINEAR);
         if(image.empty()) {
            return;
         }
      }
      const size_t plane = (size_t)job->size * job->size;
      if(image.type() != CV_8UC3 || image.total() != plane) {
         return;
      }
      if(!image.isContinuous()) {
         image = image.clone();
      }
      memcpy(&job->pixels[i * plane * 3], image.data, plane * 3);
      job->ok[i] = 1;
   }
   catch(...) {
      job->ok[i] = 0;
   }
}

static void batch_worker(BatchJob* job) {
   for(;;) {
      const size_t i = job->next.fetch_add(1);
      if(i >= job->paths.size()) {
         return;
      }
      batch_decode_one(job, i);
   }
}

static void batch_join(BatchJob* job) {
   std::lock_guard<std::mutex> lock(job->join_mutex);
   if(!job->joined) {
      for(size_t t = 0; t < job->workers.size(); ++t) {
         job->workers[t].join();
      }
      job->workers.clear();
      job->failed = 0;
      for(size_t i = 0; i < job->ok.size(); ++i) {
         if(!job->ok[i]) {
            job->failed++;
         }
      }
      job->joined = true;
   }
}

// shared: opencv_batch_free on another thread does not take it from under its reader
static std::shared_ptr<BatchJob> batch_find(size_t id) {
   std::lock_guard<std::mutex> lock(batch_mutex);
   std::map<size_t, std::shared_ptr<BatchJob> >::iterator found = batch_jobs.find(id);
   return found == batch_jobs.end() ? nullptr : found->second;
}

// What a VideoCapture or a VideoWriter object holds: a handle (shared/handle_table.h)
static constexpr HandleTable::Kind CAPTURE_KIND = HandleKind("opencv.capture");
static constexpr HandleTable::Kind WRITER_KIND = HandleKind("opencv.writer");

static void free_capture(size_t native) {
   cv::VideoCapture* capture = (cv::VideoCapture*)native;
   capture->release();
   delete capture;
}

static void free_writer(size_t native) {
   cv::VideoWriter* writer = (cv::VideoWriter*)native;
   writer->release();
   delete writer;
}

extern "C" {
   // initialize library
#ifdef _WIN32
   __declspec(dllexport)
#endif
   void load_lib(VMContext& context) {
      cv::utils::logging::setLogLevel(cv::utils::logging::LOG_LEVEL_ERROR);
   }

   // release library
#ifdef _WIN32
   __declspec(dllexport)
#endif
   void unload_lib() {
      // A batch still decoding must stop before the library goes. The VM calls this
      // for DllProxy->Unload and when the program ends with the library loaded: a
      // worker left running then would use OpenCV while exit() destroys it.
      // Take the jobs out under the lock, then join with the lock RELEASED: joining
      // while holding batch_mutex would deadlock against any thread that needs the
      // mutex to finish (opencv_batch_free, batch_find, a new batch).
      std::map<size_t, std::shared_ptr<BatchJob> > jobs;
      {
         std::lock_guard<std::mutex> lock(batch_mutex);
         jobs.swap(batch_jobs);
      }
      // nobody can read these results any more: the images not yet started are skipped
      for(std::map<size_t, std::shared_ptr<BatchJob> >::iterator it = jobs.begin(); it != jobs.end(); ++it) {
         it->second->next = it->second->paths.size();
      }
      for(std::map<size_t, std::shared_ptr<BatchJob> >::iterator it = jobs.begin(); it != jobs.end(); ++it) {
         batch_join(it->second.get());
      }
   }

   // Get video property
#ifdef _WIN32
   __declspec(dllexport)
#endif
   void opencv_video_get(VMContext& context) {
      APITOOLS_ARG(cv::VideoCapture, capture, CAPTURE_KIND, 1);
      if(capture) {
         const int prop_id = (int)APITools_GetIntValue(context, 2);
         APITOOLS_ARGS_OK;
         APITools_SetFloatValue(context, 0, capture->get(prop_id));
      }
   }

   // Opens a stream
#ifdef _WIN32
   __declspec(dllexport)
#endif
   void opencv_open_id_pref(VMContext& context) {
      APITOOLS_ARG(cv::VideoCapture, capture, CAPTURE_KIND, 1);
      if(capture) {
         const int device_id = (int)APITools_GetIntValue(context, 2);
         const int pref_id = (int)APITools_GetIntValue(context, 3);
         APITOOLS_ARGS_OK;

         // opening a device or stream can block for seconds; park for it
         bool opened;
         {
            APITools_Parked parked(context);
            opened = capture->open(device_id, pref_id);
         }
         APITools_SetIntValue(context, 0, opened);
      }
   }

   // Opens a stream
#ifdef _WIN32
   __declspec(dllexport)
#endif
   void opencv_open_id(VMContext& context) {
      APITOOLS_ARG(cv::VideoCapture, capture, CAPTURE_KIND, 1);
      if(capture) {
         const int device_id = (int)APITools_GetIntValue(context, 2);
         APITOOLS_ARGS_OK;
         bool opened;
         {
            APITools_Parked parked(context);
            opened = capture->open(device_id);
         }
         APITools_SetIntValue(context, 0, opened);
      }
   }

      // Opens a stream
#ifdef _WIN32
      __declspec(dllexport)
#endif
   void opencv_open_name(VMContext & context) {
      APITOOLS_ARG(cv::VideoCapture, capture, CAPTURE_KIND, 1);
      if(capture) {
         const std::wstring w_name = APITools_GetText(context, 2);
         APITOOLS_ARGS_OK;
         const std::string name = UnicodeToBytes(w_name);

         bool opened;
         {
            APITools_Parked parked(context);
            opened = capture->open(name.c_str());
         }
         APITools_SetIntValue(context, 0, opened);
      }
   }

   // Read in image
#ifdef _WIN32
   __declspec(dllexport)
#endif
   void opencv_video_read(VMContext& context) {
      APITOOLS_ARG(cv::VideoCapture, capture, CAPTURE_KIND, 1);
      if(capture) {
         cv::Mat image;
         {
            // waits for the next frame from a camera or stream; park meanwhile
            // (image is C memory until opencv_raw_write copies it out)
            APITools_Parked parked(context);
            capture->read(image);
         }

         size_t* image_obj = opencv_raw_write(image, context);
         APITools_SetObjectValue(context, 0, image_obj);
      }
      else {
         // no image, rather than the Int the argument came with
         APITools_SetObjectValue(context, 0, nullptr);
      }
   }

   // Set video property
#ifdef _WIN32
   __declspec(dllexport)
#endif
   void opencv_video_set(VMContext& context) {
      APITOOLS_ARG(cv::VideoCapture, capture, CAPTURE_KIND, 1);
      if(capture) {
         const int prop_id = (int)APITools_GetIntValue(context, 2);
         const double value = APITools_GetFloatValue(context, 3);
         APITOOLS_ARGS_OK;

         APITools_SetIntValue(context, 0, capture->set(prop_id, value) ? 1 : 0);
      }
   }

   // Checks if video is opened
#ifdef _WIN32
   __declspec(dllexport)
#endif
   void opencv_video_is_open(VMContext& context) {
      APITOOLS_ARG(cv::VideoCapture, capture, CAPTURE_KIND, 1);
      if(capture) {
         APITools_SetIntValue(context, 0, capture->isOpened());
      }
   }

   // Release video
#ifdef _WIN32
   __declspec(dllexport)
#endif
   void opencv_release_video_capture(VMContext& context) {
      APITools_CloseHandle(context, CAPTURE_KIND, APITools_GetIntValue(context, 0));
   }

   // Load video
#ifdef _WIN32
   __declspec(dllexport)
#endif
   void opencv_new_video_capture(VMContext& context) {
      const std::wstring w_video_path = APITools_GetText(context, 1);
      const std::string video_path = UnicodeToBytes(w_video_path);
      APITOOLS_ARGS_OK;

      cv::VideoCapture* capture;
      {
         // opening a device or stream can block for seconds; park for it
         APITools_Parked parked(context);
         capture = new cv::VideoCapture(video_path);
      }
      if(capture->isOpened()) {
         APITools_SetIntValue(context, 0, APITools_OpenHandle(CAPTURE_KIND, capture, free_capture));
      }
      else {
         delete capture;
      }
   }

   // Load video
#ifdef _WIN32
   __declspec(dllexport)
#endif
   void opencv_new_video_capture_prop(VMContext& context) {
      const std::wstring w_video_path = APITools_GetText(context, 1);
      const std::string video_path = UnicodeToBytes(w_video_path);

      const int prop_id = (int)APITools_GetIntValue(context, 2);
      APITOOLS_ARGS_OK;

      cv::VideoCapture* capture;
      {
         // opening a device or stream can block for seconds; park for it
         APITools_Parked parked(context);
         capture = new cv::VideoCapture(video_path, prop_id);
      }
      APITools_SetIntValue(context, 0, APITools_OpenHandle(CAPTURE_KIND, capture, free_capture));
   }

   // Turn on device
#ifdef _WIN32
   __declspec(dllexport)
#endif
   void opencv_new_video_capture_id(VMContext& context) {
      const int dev_id = (int)APITools_GetIntValue(context, 1);
      APITOOLS_ARGS_OK;

      cv::VideoCapture* capture;
      {
         // opening a device or stream can block for seconds; park for it
         APITools_Parked parked(context);
         capture = new cv::VideoCapture(dev_id);
      }
      if(capture->isOpened()) {
         APITools_SetIntValue(context, 0, APITools_OpenHandle(CAPTURE_KIND, capture, free_capture));
      }
      else {
         delete capture;
      }
   }

   // Turn on device
#ifdef _WIN32
   __declspec(dllexport)
#endif
   void opencv_new_video_capture_prop_id(VMContext& context) {
      const int dev_id = (int)APITools_GetIntValue(context, 1);
      const int prop_id = (int)APITools_GetIntValue(context, 2);
      APITOOLS_ARGS_OK;

      cv::VideoCapture* capture;
      {
         // opening a device or stream can block for seconds; park for it
         APITools_Parked parked(context);
         capture = new cv::VideoCapture(dev_id, prop_id);
      }
      if(capture->isOpened()) {
         APITools_SetIntValue(context, 0, APITools_OpenHandle(CAPTURE_KIND, capture, free_capture));
      }
      else {
         delete capture;
      }
   }

   // Starts decoding image files on `threads` worker threads (1 .. 64).
   // opencv_batch_start(ret Int id; String[] paths, Int size, Int threads); id 0 if refused
#ifdef _WIN32
   __declspec(dllexport)
#endif
   void opencv_batch_start(VMContext& context) {
      APITools_SetIntValue(context, 0, 0);

      APITOOLS_ARRAY(array, 1, APITOOLS_STRING_ARRAY);
      const long size = (long)APITools_GetIntValue(context, 2);
      long threads = (long)APITools_GetIntValue(context, 3);
      APITOOLS_ARGS_OK;
      if(!array || size < 1 || size > 16384) {
         return;
      }

      const size_t count = APITools_GetArraySize(array);
      if(count < 1) {
         return;
      }

      std::shared_ptr<BatchJob> job;
      try {
         job = std::make_shared<BatchJob>();
         job->size = (int)size;
         for(size_t i = 0; i < count; ++i) {
            const wchar_t* path = APITools_GetStringValue(array, i);
            if(!path) {
               return;
            }
            job->paths.push_back(path);
         }
         job->pixels.assign(count * (size_t)size * size * 3, 0);
         job->ok.assign(count, 0);

         if(threads < 1) {
            threads = 1;
         }
         if(threads > 64) {
            threads = 64;
         }
         if((size_t)threads > count) {
            threads = (long)count;
         }
         for(long t = 0; t < threads; ++t) {
            job->workers.push_back(std::thread(batch_worker, job.get()));
         }
      }
      catch(...) {
         if(job) {
            // a thread that did start must finish before the job goes
            job->next = job->paths.size();
            for(size_t t = 0; t < job->workers.size(); ++t) {
               job->workers[t].join();
            }
         }
         return;
      }

      std::lock_guard<std::mutex> lock(batch_mutex);
      const size_t id = batch_next_id++;
      batch_jobs[id] = std::move(job);
      APITools_SetIntValue(context, 0, id);
   }

   // Waits for a batch to finish: how many images could not be decoded, -1 for no such batch.
   // opencv_batch_wait(ret Int failed; Int id)
#ifdef _WIN32
   __declspec(dllexport)
#endif
   void opencv_batch_wait(VMContext& context) {
      const size_t id = APITools_GetIntValue(context, 1);
      APITOOLS_ARGS_OK;
      const std::shared_ptr<BatchJob> job = batch_find(id);
      if(!job) {
         APITools_SetIntValue(context, 0, (size_t)-1);
         return;
      }

      {
         APITools_Parked parked(context);
         batch_join(job.get());
      }
      APITools_SetIntValue(context, 0, job->failed);
   }

   // The pixels of image `index` of a finished batch (BGR, size x size x 3), Nil if it failed.
   // opencv_batch_get(ret Byte[]; Int id, Int index)
#ifdef _WIN32
   __declspec(dllexport)
#endif
   void opencv_batch_get(VMContext& context) {
      const size_t id = APITools_GetIntValue(context, 1);
      const size_t index = APITools_GetIntValue(context, 2);
      APITOOLS_ARGS_OK;
      const std::shared_ptr<BatchJob> job = batch_find(id);
      if(!job || !job->joined || index >= job->paths.size() || !job->ok[index]) {
         return;
      }

      const size_t bytes = (size_t)job->size * job->size * 3;
      size_t* array = APITools_MakeByteArray(context, bytes);
      memcpy((unsigned char*)(array + 3), &job->pixels[index * bytes], bytes);
      APITOOLS_ARRAY_REF(holder, 0, APITOOLS_BYTE_ARRAY);
      if(holder) {
         holder[0] = (size_t)array;
         APITools_SetObjectValue(context, 0, holder);
      }
   }

   // Waits for the batch if need be and frees it.
   // opencv_batch_free(Int id)
#ifdef _WIN32
   __declspec(dllexport)
#endif
   void opencv_batch_free(VMContext& context) {
      const size_t id = APITools_GetIntValue(context, 0);
      APITOOLS_ARGS_OK;
      std::shared_ptr<BatchJob> job;
      {
         std::lock_guard<std::mutex> lock(batch_mutex);
         std::map<size_t, std::shared_ptr<BatchJob> >::iterator found = batch_jobs.find(id);
         if(found != batch_jobs.end()) {
            job = found->second;
            batch_jobs.erase(found);
         }
      }
      if(job) {
         APITools_Parked parked(context);
         batch_join(job.get());
         job.reset();
      }
   }

   // Load image from memory
#ifdef _WIN32
   __declspec(dllexport)
#endif
   void opencv_load_image_bytes(VMContext& context) {
      APITools_SetObjectValue(context, 0, nullptr);

      // get parameters
      APITOOLS_ARRAY(input_array, 1, APITOOLS_BYTE_ARRAY);
      const size_t input_size = APITools_GetArraySize(input_array);
      const unsigned char* input_bytes = (unsigned char*)APITools_GetArray(input_array);
      if(!input_bytes || !input_size) {
         // no image; imdecode throws for it
         return;
      }

      try {
         std::vector<uchar> image_data(input_bytes, input_bytes + input_size);
         cv::Mat image = cv::imdecode(image_data, cv::IMREAD_UNCHANGED);
         if(!image.empty()) {
            APITools_SetObjectValue(context, 0, opencv_raw_write(image, context));
         }
      }
      catch(const std::exception&) {
         // a header claiming more pixels than OpenCV takes: the caller gets Nil
      }
   }

   // Determines if an image is empty
#ifdef _WIN32
   __declspec(dllexport)
#endif
   void opencv_is_empty_image(VMContext& context) {
      APITOOLS_OBJECT(image_obj, 1, L"API.OpenCV.Image");

      cv::Mat image = opencv_raw_read(image_obj, context);
      APITools_SetIntValue(context, 0, image.empty());
   }

   // Load image from file
#ifdef _WIN32
   __declspec(dllexport)
#endif
   void opencv_load_image_path(VMContext& context) {
      const std::wstring w_image_path = APITools_GetText(context, 1);
      APITOOLS_ARGS_OK;

      APITools_SetObjectValue(context, 0, nullptr);
      try {
         cv::Mat image = opencv_read_file(w_image_path);
         if(!image.empty()) {
            APITools_SetObjectValue(context, 0, opencv_raw_write(image, context));
         }
      }
      catch(const std::exception&) {
         // a header claiming more pixels than OpenCV takes: the caller gets Nil
      }
   }

   // Display image
#ifdef _WIN32
   __declspec(dllexport)
#endif
   void opencv_show_image(VMContext& context) try {
      APITOOLS_OBJECT(image_obj, 0, L"API.OpenCV.Image");

      const std::wstring w_title = APITools_GetText(context, 1);
      const std::string title = UnicodeToBytes(w_title);

      const double scaling = APITools_GetFloatValue(context, 2);
      APITOOLS_ARGS_OK;

      cv::Mat image = opencv_raw_read(image_obj, context);

      // resize
      cv::Mat resized_image;
      cv::resize(image, resized_image, cv::Size(), scaling, scaling, cv::INTER_LINEAR);

      {
         // waitKey pumps the window for the given time; park meanwhile
         // (resized_image is C memory)
         APITools_Parked parked(context);
         cv::imshow(title, resized_image);
         cv::waitKey(250);
      }
   }
   catch(const std::exception& e) {
      opencv_refused(e);
   }

   // Display image
#ifdef _WIN32
   __declspec(dllexport)
#endif
   void opencv_show_image_ms(VMContext& context) try {
      APITOOLS_OBJECT(image_obj, 0, L"API.OpenCV.Image");

      const std::wstring w_title = APITools_GetText(context, 1);
      const std::string title = UnicodeToBytes(w_title);

      const double scaling = APITools_GetFloatValue(context, 2);

      const int wait = (int)APITools_GetIntValue(context, 3);
      APITOOLS_ARGS_OK;

      cv::Mat image = opencv_raw_read(image_obj, context);

      // resize
      cv::Mat resized_image;
      cv::resize(image, resized_image, cv::Size(), scaling, scaling, cv::INTER_LINEAR);

      {
         // waitKey pumps the window for the given time; park meanwhile
         // (resized_image is C memory)
         APITools_Parked parked(context);
         cv::imshow(title, resized_image);
         cv::waitKey(wait);
      }
   }
   catch(const std::exception& e) {
      opencv_refused(e);
   }

   // Draw a rectangle on image
#ifdef _WIN32
   __declspec(dllexport)
#endif
   void opencv_draw_rect(VMContext& context) try {
      APITOOLS_OBJECT(image_in_obj, 1, L"API.OpenCV.Image");
      APITOOLS_OBJECT(rect_obj, 2, L"API.OpenCV.Rect");
      APITOOLS_OBJECT(color_obj, 3, L"API.OpenCV.Scalar");
      const long thickness = (long)APITools_GetIntValue(context, 4);
      const long type = (long)APITools_GetIntValue(context, 5);
      APITOOLS_ARGS_OK;

      if(!image_in_obj || !rect_obj || !color_obj) {
         APITools_SetObjectValue(context, 0, 0);
         return;
      }

      cv::Mat image = opencv_raw_read(image_in_obj, context);
      if(image.empty()) {
         APITools_SetObjectValue(context, 0, 0);
         return;
      }

      const long left = (long)rect_obj[0];
      const long top = (long)rect_obj[1];
      const long width = (long)rect_obj[2];
      const long height = (long)rect_obj[3];

      const double r = *((double*)&color_obj[0]);
      const double g = *((double*)&color_obj[1]);
      const double b = *((double*)&color_obj[2]);
      const double a = *((double*)&color_obj[3]);

      cv::rectangle(image, cv::Rect(left, top, width, height), cv::Scalar(r, g, b, a), thickness, type);

      size_t* image_out_obj = opencv_raw_write(image, context);
      APITools_SetObjectValue(context, 0, image_out_obj);
   }
   catch(const std::exception& e) {
      opencv_refused(e);
   }

   // Draw a circle on image
#ifdef _WIN32
   __declspec(dllexport)
#endif
   void opencv_draw_circle(VMContext& context) try {
      APITOOLS_OBJECT(image_in_obj, 1, L"API.OpenCV.Image");
      APITOOLS_OBJECT(pt_obj, 2, L"API.OpenCV.Point");
      const long radius = (long)APITools_GetIntValue(context, 3);
      APITOOLS_OBJECT(color_obj, 4, L"API.OpenCV.Scalar");
      const long thickness = (long)APITools_GetIntValue(context, 5);
      const long type = (long)APITools_GetIntValue(context, 6);
      APITOOLS_ARGS_OK;

      if(!image_in_obj || !pt_obj || !color_obj) {
         APITools_SetObjectValue(context, 0, 0);
         return;
      }

      cv::Mat image = opencv_raw_read(image_in_obj, context);
      if(image.empty()) {
         APITools_SetObjectValue(context, 0, 0);
         return;
      }

      const long x = (long)pt_obj[0];
      const long y = (long)pt_obj[1];

      const double r = *((double*)&color_obj[0]);
      const double g = *((double*)&color_obj[1]);
      const double b = *((double*)&color_obj[2]);
      const double a = *((double*)&color_obj[3]);

      cv::circle(image, cv::Point(x, y), radius, cv::Scalar(r, g, b, a), thickness, type);

      size_t* image_out_obj = opencv_raw_write(image, context);
      APITools_SetObjectValue(context, 0, image_out_obj);
   }
   catch(const std::exception& e) {
      opencv_refused(e);
   }

   // Draw text on image
#ifdef _WIN32
   __declspec(dllexport)
#endif
   void opencv_draw_text(VMContext& context) try {
      APITOOLS_OBJECT(image_in_obj, 1, L"API.OpenCV.Image");

      const std::wstring w_text = APITools_GetText(context, 2);
      const std::string text = UnicodeToBytes(w_text);

      APITOOLS_OBJECT(pt_obj, 3, L"API.OpenCV.Point");
      const long font_face = (long)APITools_GetIntValue(context, 4);
      const double scale = APITools_GetFloatValue(context, 5);
      APITOOLS_OBJECT(color_obj, 6, L"API.OpenCV.Scalar");
      const long thickness = (long)APITools_GetIntValue(context, 7);
      const long type = (long)APITools_GetIntValue(context, 8);
      APITOOLS_ARGS_OK;

      if(!image_in_obj || !pt_obj || !color_obj) {
         APITools_SetObjectValue(context, 0, 0);
         return;
      }

      cv::Mat image = opencv_raw_read(image_in_obj, context);
      if(image.empty()) {
         APITools_SetObjectValue(context, 0, 0);
         return;
      }

      const long x = (long)pt_obj[0];
      const long y = (long)pt_obj[1];

      const double r = *((double*)&color_obj[0]);
      const double g = *((double*)&color_obj[1]);
      const double b = *((double*)&color_obj[2]);
      const double a = *((double*)&color_obj[3]);

      cv::putText(image, text, cv::Point(x, y), font_face, scale, cv::Scalar(r, g, b, a), thickness, type);

      size_t* image_out_obj = opencv_raw_write(image, context);
      APITools_SetObjectValue(context, 0, image_out_obj);
   }
   catch(const std::exception& e) {
      opencv_refused(e);
   }

   // Resize an image
#ifdef _WIN32
   __declspec(dllexport)
#endif
   void opencv_resize_image(VMContext& context) try {
      APITOOLS_OBJECT(image_in_obj, 1, L"API.OpenCV.Image");
      APITOOLS_OBJECT(size_obj, 2, L"API.OpenCV.Size");
      const double fx = APITools_GetFloatValue(context, 3);
      const double fy = APITools_GetFloatValue(context, 4);
      const long interpolation = (long)APITools_GetIntValue(context, 5);
      APITOOLS_ARGS_OK;

      if(!image_in_obj) {
         APITools_SetObjectValue(context, 0, 0);
         return;
      }

      cv::Mat image = opencv_raw_read(image_in_obj, context);
      if(image.empty()) {
         APITools_SetObjectValue(context, 0, 0);
         return;
      }

      if(size_obj) {
         const long width = (long)size_obj[0];
         const long height = (long)size_obj[1];

         cv::resize(image, image, cv::Size(width, height), fx, fy, interpolation);
      }
      else {
         cv::resize(image, image, cv::Size(), fx, fy, interpolation);
      }

      size_t* image_out_obj = opencv_raw_write(image, context);
      APITools_SetObjectValue(context, 0, image_out_obj);
   }
   catch(const std::exception& e) {
      opencv_refused(e);
   }

   //
   // --- Color Conversion ---
   //

   // Convert image color space
#ifdef _WIN32
   __declspec(dllexport)
#endif
   void opencv_cvt_color(VMContext& context) try {
      APITOOLS_OBJECT(image_obj, 1, L"API.OpenCV.Image");
      const int code = (int)APITools_GetIntValue(context, 2);
      APITOOLS_ARGS_OK;

      if(!image_obj) {
         APITools_SetObjectValue(context, 0, 0);
         return;
      }

      cv::Mat image = opencv_raw_read(image_obj, context);
      if(image.empty()) {
         APITools_SetObjectValue(context, 0, 0);
         return;
      }

      cv::Mat result;
      cv::cvtColor(image, result, code);

      size_t* out_obj = opencv_raw_write(result, context);
      APITools_SetObjectValue(context, 0, out_obj);
   }
   catch(const std::exception& e) {
      opencv_refused(e);
   }

   //
   // --- Filtering ---
   //

   // Apply Gaussian blur to image
#ifdef _WIN32
   __declspec(dllexport)
#endif
   void opencv_gaussian_blur(VMContext& context) try {
      APITOOLS_OBJECT(image_obj, 1, L"API.OpenCV.Image");
      const int ksize_w = (int)APITools_GetIntValue(context, 2);
      const int ksize_h = (int)APITools_GetIntValue(context, 3);
      const double sigmaX = APITools_GetFloatValue(context, 4);
      APITOOLS_ARGS_OK;

      if(!image_obj) {
         APITools_SetObjectValue(context, 0, 0);
         return;
      }

      cv::Mat image = opencv_raw_read(image_obj, context);
      if(image.empty()) {
         APITools_SetObjectValue(context, 0, 0);
         return;
      }

      cv::Mat result;
      cv::GaussianBlur(image, result, cv::Size(ksize_w, ksize_h), sigmaX);

      size_t* out_obj = opencv_raw_write(result, context);
      APITools_SetObjectValue(context, 0, out_obj);
   }
   catch(const std::exception& e) {
      opencv_refused(e);
   }

   // Apply median blur to image
#ifdef _WIN32
   __declspec(dllexport)
#endif
   void opencv_median_blur(VMContext& context) try {
      APITOOLS_OBJECT(image_obj, 1, L"API.OpenCV.Image");
      const int ksize = (int)APITools_GetIntValue(context, 2);
      APITOOLS_ARGS_OK;

      if(!image_obj) {
         APITools_SetObjectValue(context, 0, 0);
         return;
      }

      cv::Mat image = opencv_raw_read(image_obj, context);
      if(image.empty()) {
         APITools_SetObjectValue(context, 0, 0);
         return;
      }

      cv::Mat result;
      cv::medianBlur(image, result, ksize);

      size_t* out_obj = opencv_raw_write(result, context);
      APITools_SetObjectValue(context, 0, out_obj);
   }
   catch(const std::exception& e) {
      opencv_refused(e);
   }

   // Apply bilateral filter to image
#ifdef _WIN32
   __declspec(dllexport)
#endif
   void opencv_bilateral_filter(VMContext& context) try {
      APITOOLS_OBJECT(image_obj, 1, L"API.OpenCV.Image");
      const int d = (int)APITools_GetIntValue(context, 2);
      const double sigmaColor = APITools_GetFloatValue(context, 3);
      const double sigmaSpace = APITools_GetFloatValue(context, 4);
      APITOOLS_ARGS_OK;

      if(!image_obj) {
         APITools_SetObjectValue(context, 0, 0);
         return;
      }

      cv::Mat image = opencv_raw_read(image_obj, context);
      if(image.empty()) {
         APITools_SetObjectValue(context, 0, 0);
         return;
      }

      cv::Mat result;
      cv::bilateralFilter(image, result, d, sigmaColor, sigmaSpace);

      size_t* out_obj = opencv_raw_write(result, context);
      APITools_SetObjectValue(context, 0, out_obj);
   }
   catch(const std::exception& e) {
      opencv_refused(e);
   }

   //
   // --- Edge Detection ---
   //

   // Apply Canny edge detection
#ifdef _WIN32
   __declspec(dllexport)
#endif
   void opencv_canny(VMContext& context) try {
      APITOOLS_OBJECT(image_obj, 1, L"API.OpenCV.Image");
      const double threshold1 = APITools_GetFloatValue(context, 2);
      const double threshold2 = APITools_GetFloatValue(context, 3);
      APITOOLS_ARGS_OK;

      if(!image_obj) {
         APITools_SetObjectValue(context, 0, 0);
         return;
      }

      cv::Mat image = opencv_raw_read(image_obj, context);
      if(image.empty()) {
         APITools_SetObjectValue(context, 0, 0);
         return;
      }

      cv::Mat result;
      cv::Canny(image, result, threshold1, threshold2);

      size_t* out_obj = opencv_raw_write(result, context);
      APITools_SetObjectValue(context, 0, out_obj);
   }
   catch(const std::exception& e) {
      opencv_refused(e);
   }

   // Apply Sobel edge detection
#ifdef _WIN32
   __declspec(dllexport)
#endif
   void opencv_sobel(VMContext& context) try {
      APITOOLS_OBJECT(image_obj, 1, L"API.OpenCV.Image");
      const int ddepth = (int)APITools_GetIntValue(context, 2);
      const int dx = (int)APITools_GetIntValue(context, 3);
      const int dy = (int)APITools_GetIntValue(context, 4);
      APITOOLS_ARGS_OK;

      if(!image_obj) {
         APITools_SetObjectValue(context, 0, 0);
         return;
      }

      cv::Mat image = opencv_raw_read(image_obj, context);
      if(image.empty()) {
         APITools_SetObjectValue(context, 0, 0);
         return;
      }

      cv::Mat result;
      cv::Sobel(image, result, ddepth, dx, dy);

      size_t* out_obj = opencv_raw_write(result, context);
      APITools_SetObjectValue(context, 0, out_obj);
   }
   catch(const std::exception& e) {
      opencv_refused(e);
   }

   //
   // --- Threshold ---
   //

   // Apply threshold to image
#ifdef _WIN32
   __declspec(dllexport)
#endif
   void opencv_threshold(VMContext& context) try {
      APITOOLS_OBJECT(image_obj, 1, L"API.OpenCV.Image");
      const double thresh = APITools_GetFloatValue(context, 2);
      const double maxval = APITools_GetFloatValue(context, 3);
      const int type = (int)APITools_GetIntValue(context, 4);
      APITOOLS_ARGS_OK;

      if(!image_obj) {
         APITools_SetObjectValue(context, 0, 0);
         return;
      }

      cv::Mat image = opencv_raw_read(image_obj, context);
      if(image.empty()) {
         APITools_SetObjectValue(context, 0, 0);
         return;
      }

      cv::Mat result;
      cv::threshold(image, result, thresh, maxval, type);

      size_t* out_obj = opencv_raw_write(result, context);
      APITools_SetObjectValue(context, 0, out_obj);
   }
   catch(const std::exception& e) {
      opencv_refused(e);
   }

   // Apply adaptive threshold to image
#ifdef _WIN32
   __declspec(dllexport)
#endif
   void opencv_adaptive_threshold(VMContext& context) try {
      APITOOLS_OBJECT(image_obj, 1, L"API.OpenCV.Image");
      const double maxval = APITools_GetFloatValue(context, 2);
      const int adaptive_method = (int)APITools_GetIntValue(context, 3);
      const int threshold_type = (int)APITools_GetIntValue(context, 4);
      const int block_size = (int)APITools_GetIntValue(context, 5);
      const double C = APITools_GetFloatValue(context, 6);
      APITOOLS_ARGS_OK;

      if(!image_obj) {
         APITools_SetObjectValue(context, 0, 0);
         return;
      }

      cv::Mat image = opencv_raw_read(image_obj, context);
      if(image.empty()) {
         APITools_SetObjectValue(context, 0, 0);
         return;
      }

      cv::Mat result;
      cv::adaptiveThreshold(image, result, maxval, adaptive_method, threshold_type, block_size, C);

      size_t* out_obj = opencv_raw_write(result, context);
      APITools_SetObjectValue(context, 0, out_obj);
   }
   catch(const std::exception& e) {
      opencv_refused(e);
   }

   //
   // --- Morphology ---
   //

   // Apply erosion to image
#ifdef _WIN32
   __declspec(dllexport)
#endif
   void opencv_erode(VMContext& context) try {
      APITOOLS_OBJECT(image_obj, 1, L"API.OpenCV.Image");
      const int shape = (int)APITools_GetIntValue(context, 2);
      const int ksize_w = (int)APITools_GetIntValue(context, 3);
      const int ksize_h = (int)APITools_GetIntValue(context, 4);
      APITOOLS_ARGS_OK;

      if(!image_obj) {
         APITools_SetObjectValue(context, 0, 0);
         return;
      }

      cv::Mat image = opencv_raw_read(image_obj, context);
      if(image.empty()) {
         APITools_SetObjectValue(context, 0, 0);
         return;
      }

      cv::Mat kernel = cv::getStructuringElement(shape, cv::Size(ksize_w, ksize_h));
      cv::Mat result;
      cv::erode(image, result, kernel);

      size_t* out_obj = opencv_raw_write(result, context);
      APITools_SetObjectValue(context, 0, out_obj);
   }
   catch(const std::exception& e) {
      opencv_refused(e);
   }

   // Apply dilation to image
#ifdef _WIN32
   __declspec(dllexport)
#endif
   void opencv_dilate(VMContext& context) try {
      APITOOLS_OBJECT(image_obj, 1, L"API.OpenCV.Image");
      const int shape = (int)APITools_GetIntValue(context, 2);
      const int ksize_w = (int)APITools_GetIntValue(context, 3);
      const int ksize_h = (int)APITools_GetIntValue(context, 4);
      APITOOLS_ARGS_OK;

      if(!image_obj) {
         APITools_SetObjectValue(context, 0, 0);
         return;
      }

      cv::Mat image = opencv_raw_read(image_obj, context);
      if(image.empty()) {
         APITools_SetObjectValue(context, 0, 0);
         return;
      }

      cv::Mat kernel = cv::getStructuringElement(shape, cv::Size(ksize_w, ksize_h));
      cv::Mat result;
      cv::dilate(image, result, kernel);

      size_t* out_obj = opencv_raw_write(result, context);
      APITools_SetObjectValue(context, 0, out_obj);
   }
   catch(const std::exception& e) {
      opencv_refused(e);
   }

   // Apply morphological operation to image
#ifdef _WIN32
   __declspec(dllexport)
#endif
   void opencv_morphology_ex(VMContext& context) try {
      APITOOLS_OBJECT(image_obj, 1, L"API.OpenCV.Image");
      const int op = (int)APITools_GetIntValue(context, 2);
      const int shape = (int)APITools_GetIntValue(context, 3);
      const int ksize_w = (int)APITools_GetIntValue(context, 4);
      const int ksize_h = (int)APITools_GetIntValue(context, 5);
      APITOOLS_ARGS_OK;

      if(!image_obj) {
         APITools_SetObjectValue(context, 0, 0);
         return;
      }

      cv::Mat image = opencv_raw_read(image_obj, context);
      if(image.empty()) {
         APITools_SetObjectValue(context, 0, 0);
         return;
      }

      cv::Mat kernel = cv::getStructuringElement(shape, cv::Size(ksize_w, ksize_h));
      cv::Mat result;
      cv::morphologyEx(image, result, op, kernel);

      size_t* out_obj = opencv_raw_write(result, context);
      APITools_SetObjectValue(context, 0, out_obj);
   }
   catch(const std::exception& e) {
      opencv_refused(e);
   }

   //
   // --- Utility ---
   //

   // Save image to file
#ifdef _WIN32
   __declspec(dllexport)
#endif
   void opencv_save_image(VMContext& context) try {
      APITOOLS_OBJECT(image_obj, 1, L"API.OpenCV.Image");
      const std::wstring w_path = APITools_GetText(context, 2);
      APITOOLS_ARGS_OK;

      if(!image_obj) {
         APITools_SetIntValue(context, 0, 0);
         return;
      }

      cv::Mat image = opencv_raw_read(image_obj, context);
      if(image.empty()) {
         APITools_SetIntValue(context, 0, 0);
         return;
      }

      const bool success = opencv_write_file(w_path, image);
      APITools_SetIntValue(context, 0, success ? 1 : 0);
   }
   catch(const std::exception& e) {
      opencv_refused(e);
   }

   // Flip image
#ifdef _WIN32
   __declspec(dllexport)
#endif
   void opencv_flip(VMContext& context) try {
      APITOOLS_OBJECT(image_obj, 1, L"API.OpenCV.Image");
      const int flip_code = (int)APITools_GetIntValue(context, 2);
      APITOOLS_ARGS_OK;

      if(!image_obj) {
         APITools_SetObjectValue(context, 0, 0);
         return;
      }

      cv::Mat image = opencv_raw_read(image_obj, context);
      if(image.empty()) {
         APITools_SetObjectValue(context, 0, 0);
         return;
      }

      cv::Mat result;
      cv::flip(image, result, flip_code);

      size_t* out_obj = opencv_raw_write(result, context);
      APITools_SetObjectValue(context, 0, out_obj);
   }
   catch(const std::exception& e) {
      opencv_refused(e);
   }

   // Crop image using ROI
#ifdef _WIN32
   __declspec(dllexport)
#endif
   void opencv_crop(VMContext& context) {
      APITOOLS_OBJECT(image_obj, 1, L"API.OpenCV.Image");
      APITOOLS_OBJECT(rect_obj, 2, L"API.OpenCV.Rect");

      if(!image_obj || !rect_obj) {
         APITools_SetObjectValue(context, 0, 0);
         return;
      }

      cv::Mat image = opencv_raw_read(image_obj, context);
      if(image.empty()) {
         APITools_SetObjectValue(context, 0, 0);
         return;
      }

      const long x = (long)rect_obj[0];
      const long y = (long)rect_obj[1];
      const long width = (long)rect_obj[2];
      const long height = (long)rect_obj[3];

      cv::Rect roi(x, y, width, height);
      cv::Mat result = image(roi).clone();

      size_t* out_obj = opencv_raw_write(result, context);
      APITools_SetObjectValue(context, 0, out_obj);
   }

   // Clone image (deep copy)
#ifdef _WIN32
   __declspec(dllexport)
#endif
   void opencv_clone(VMContext& context) {
      APITOOLS_OBJECT(image_obj, 1, L"API.OpenCV.Image");

      if(!image_obj) {
         APITools_SetObjectValue(context, 0, 0);
         return;
      }

      cv::Mat image = opencv_raw_read(image_obj, context);
      if(image.empty()) {
         APITools_SetObjectValue(context, 0, 0);
         return;
      }

      cv::Mat result = image.clone();

      size_t* out_obj = opencv_raw_write(result, context);
      APITools_SetObjectValue(context, 0, out_obj);
   }

   // Convert image to a given format
#ifdef _WIN32
   __declspec(dllexport)
#endif
   void opencv_convert_image_format(VMContext& context) {
      APITOOLS_ARRAY_HOLDER(output_holder, 0, APITOOLS_BYTE_ARRAY);

      APITOOLS_OBJECT(image_obj, 1, L"API.OpenCV.Image");
      const size_t output_format = APITools_GetIntValue(context, 2);
      APITOOLS_ARGS_OK;

      cv::Mat image = opencv_raw_read(image_obj, context);
      if(image.empty()) {
         output_holder[0] = 0;
         return;
      }

      std::vector<unsigned char> ouput_bytes = convert_image_bytes(image, output_format);

      // copy output
      size_t* output_byte_array = APITools_MakeByteArray(context, ouput_bytes.size());
      unsigned char* output_byte_array_buffer = reinterpret_cast<unsigned char*>(output_byte_array + 3);
      memcpy(output_byte_array_buffer, ouput_bytes.data(), ouput_bytes.size());
      output_holder[0] = (size_t)output_byte_array;
   }

   //
   // --- Contour Detection ---
   //

   // Find contours in image
   // Returns Int[] with format: [count, size0, size1, ..., sizeN-1, x0, y0, x1, y1, ...]
#ifdef _WIN32
   __declspec(dllexport)
#endif
   void opencv_find_contours(VMContext& context) try {
      APITOOLS_ARRAY_HOLDER(output_holder, 0, APITOOLS_INT_ARRAY);

      APITOOLS_OBJECT(image_obj, 1, L"API.OpenCV.Image");
      const int mode = (int)APITools_GetIntValue(context, 2);
      const int method = (int)APITools_GetIntValue(context, 3);
      APITOOLS_ARGS_OK;

      if(!image_obj) {
         output_holder[0] = 0;
         return;
      }

      cv::Mat image = opencv_raw_read(image_obj, context);
      if(image.empty()) {
         output_holder[0] = 0;
         return;
      }

      std::vector<std::vector<cv::Point>> contours;
      cv::findContours(image, contours, mode, method);

      // Count total points
      size_t total_points = 0;
      for(const auto& contour : contours) {
         total_points += contour.size();
      }

      // Format: [count, size0, size1, ..., sizeN-1, x0, y0, x1, y1, ...]
      const size_t array_size = 1 + contours.size() + total_points * 2;
      size_t* int_array = APITools_MakeIntArray(context, array_size);

      // Set count
      APITools_SetIntArrayElement(int_array, 0, (long)contours.size());

      // Set sizes
      for(size_t i = 0; i < contours.size(); ++i) {
         APITools_SetIntArrayElement(int_array, 1 + i, (long)contours[i].size());
      }

      // Set flattened points
      size_t idx = 1 + contours.size();
      for(const auto& contour : contours) {
         for(const auto& pt : contour) {
            APITools_SetIntArrayElement(int_array, idx++, (long)pt.x);
            APITools_SetIntArrayElement(int_array, idx++, (long)pt.y);
         }
      }

      output_holder[0] = (size_t)int_array;
   }
   catch(const std::exception& e) {
      opencv_refused(e);
   }

   // Draw contours on image
#ifdef _WIN32
   __declspec(dllexport)
#endif
   void opencv_draw_contours(VMContext& context) try {
      APITOOLS_OBJECT(image_in_obj, 1, L"API.OpenCV.Image");
      APITOOLS_ARRAY(contours_array, 2, APITOOLS_INT_ARRAY);
      const int contour_idx = (int)APITools_GetIntValue(context, 3);
      APITOOLS_OBJECT(color_obj, 4, L"API.OpenCV.Scalar");
      const int thickness = (int)APITools_GetIntValue(context, 5);
      APITOOLS_ARGS_OK;

      if(!image_in_obj || !contours_array || !color_obj) {
         APITools_SetObjectValue(context, 0, 0);
         return;
      }

      cv::Mat image = opencv_raw_read(image_in_obj, context);
      if(image.empty()) {
         APITools_SetObjectValue(context, 0, 0);
         return;
      }

      // Deserialize contours from Int[]
      const long count = APITools_GetIntArrayElement(contours_array, 0);

      std::vector<std::vector<cv::Point>> contours(count);
      size_t idx = 1 + count;
      for(long i = 0; i < count; ++i) {
         const long sz = APITools_GetIntArrayElement(contours_array, 1 + i);
         contours[i].resize(sz);
         for(long j = 0; j < sz; ++j) {
            const long x = APITools_GetIntArrayElement(contours_array, idx++);
            const long y = APITools_GetIntArrayElement(contours_array, idx++);
            contours[i][j] = cv::Point(x, y);
         }
      }

      const double r = *((double*)&color_obj[0]);
      const double g = *((double*)&color_obj[1]);
      const double b = *((double*)&color_obj[2]);
      const double a = *((double*)&color_obj[3]);

      cv::drawContours(image, contours, contour_idx, cv::Scalar(r, g, b, a), thickness);

      size_t* image_out_obj = opencv_raw_write(image, context);
      APITools_SetObjectValue(context, 0, image_out_obj);
   }
   catch(const std::exception& e) {
      opencv_refused(e);
   }

   // Compute contour area
#ifdef _WIN32
   __declspec(dllexport)
#endif
   void opencv_contour_area(VMContext& context) try {
      APITOOLS_ARRAY(contours_array, 1, APITOOLS_INT_ARRAY);
      const int index = (int)APITools_GetIntValue(context, 2);
      APITOOLS_ARGS_OK;

      if(!contours_array) {
         APITools_SetFloatValue(context, 0, 0.0);
         return;
      }

      const long count = APITools_GetIntArrayElement(contours_array, 0);
      if(index < 0 || index >= count) {
         APITools_SetFloatValue(context, 0, 0.0);
         return;
      }

      // Skip to the target contour
      size_t idx = 1 + count;
      for(int i = 0; i < index; ++i) {
         const long sz = APITools_GetIntArrayElement(contours_array, 1 + i);
         idx += sz * 2;
      }

      const long sz = APITools_GetIntArrayElement(contours_array, 1 + index);
      std::vector<cv::Point> contour(sz);
      for(long j = 0; j < sz; ++j) {
         const long x = APITools_GetIntArrayElement(contours_array, idx++);
         const long y = APITools_GetIntArrayElement(contours_array, idx++);
         contour[j] = cv::Point(x, y);
      }

      const double area = cv::contourArea(contour);
      APITools_SetFloatValue(context, 0, area);
   }
   catch(const std::exception& e) {
      opencv_refused(e);
   }

   // Compute bounding rectangle for a contour
#ifdef _WIN32
   __declspec(dllexport)
#endif
   void opencv_bounding_rect(VMContext& context) try {
      APITOOLS_ARRAY(contours_array, 1, APITOOLS_INT_ARRAY);
      const int index = (int)APITools_GetIntValue(context, 2);
      APITOOLS_ARGS_OK;

      if(!contours_array) {
         APITools_SetObjectValue(context, 0, 0);
         return;
      }

      const long count = APITools_GetIntArrayElement(contours_array, 0);
      if(index < 0 || index >= count) {
         APITools_SetObjectValue(context, 0, 0);
         return;
      }

      // Skip to the target contour
      size_t idx = 1 + count;
      for(int i = 0; i < index; ++i) {
         const long sz = APITools_GetIntArrayElement(contours_array, 1 + i);
         idx += sz * 2;
      }

      const long sz = APITools_GetIntArrayElement(contours_array, 1 + index);
      std::vector<cv::Point> contour(sz);
      for(long j = 0; j < sz; ++j) {
         const long x = APITools_GetIntArrayElement(contours_array, idx++);
         const long y = APITools_GetIntArrayElement(contours_array, idx++);
         contour[j] = cv::Point(x, y);
      }

      cv::Rect rect = cv::boundingRect(contour);

      size_t* rect_obj = APITools_CreateObject(context, L"API.OpenCV.Rect");
      rect_obj[0] = rect.x;
      rect_obj[1] = rect.y;
      rect_obj[2] = rect.width;
      rect_obj[3] = rect.height;

      APITools_SetObjectValue(context, 0, rect_obj);
   }
   catch(const std::exception& e) {
      opencv_refused(e);
   }

   //
   // --- VideoWriter ---
   //

   // Create a new VideoWriter
#ifdef _WIN32
   __declspec(dllexport)
#endif
   void opencv_new_video_writer(VMContext& context) try {
      const std::wstring w_filename = APITools_GetText(context, 1);
      const std::string filename = UnicodeToBytes(w_filename);
      const int fourcc = (int)APITools_GetIntValue(context, 2);
      const double fps = APITools_GetFloatValue(context, 3);
      const int width = (int)APITools_GetIntValue(context, 4);
      const int height = (int)APITools_GetIntValue(context, 5);
      APITOOLS_ARGS_OK;

      cv::VideoWriter* writer = new cv::VideoWriter(filename, fourcc, fps, cv::Size(width, height));
      if(writer->isOpened()) {
         APITools_SetIntValue(context, 0, APITools_OpenHandle(WRITER_KIND, writer, free_writer));
      }
      else {
         delete writer;
         APITools_SetIntValue(context, 0, 0);
      }
   }
   catch(const std::exception& e) {
      opencv_refused(e);
   }

   // Write a frame to VideoWriter
#ifdef _WIN32
   __declspec(dllexport)
#endif
   void opencv_video_writer_write(VMContext& context) {
      APITOOLS_ARG(cv::VideoWriter, writer, WRITER_KIND, 0);
      APITOOLS_OBJECT(image_obj, 1, L"API.OpenCV.Image");

      if(writer && image_obj) {
         cv::Mat image = opencv_raw_read(image_obj, context);
         if(!image.empty()) {
            writer->write(image);
         }
      }
   }

   // Check if VideoWriter is opened
#ifdef _WIN32
   __declspec(dllexport)
#endif
   void opencv_video_writer_is_open(VMContext& context) {
      APITOOLS_ARG(cv::VideoWriter, writer, WRITER_KIND, 1);
      if(writer) {
         APITools_SetIntValue(context, 0, writer->isOpened() ? 1 : 0);
      }
      else {
         APITools_SetIntValue(context, 0, 0);
      }
   }

   // Release VideoWriter
#ifdef _WIN32
   __declspec(dllexport)
#endif
   void opencv_video_writer_release(VMContext& context) {
      APITools_CloseHandle(context, WRITER_KIND, APITools_GetIntValue(context, 0));
   }

   // Compute FourCC code
#ifdef _WIN32
   __declspec(dllexport)
#endif
   void opencv_video_writer_fourcc(VMContext& context) {
      const int c1 = (int)APITools_GetIntValue(context, 1);
      const int c2 = (int)APITools_GetIntValue(context, 2);
      const int c3 = (int)APITools_GetIntValue(context, 3);
      const int c4 = (int)APITools_GetIntValue(context, 4);
      APITOOLS_ARGS_OK;

      const int fourcc = cv::VideoWriter::fourcc((char)c1, (char)c2, (char)c3, (char)c4);
      APITools_SetIntValue(context, 0, fourcc);
   }

   //
   // --- Geometric Transforms ---
   //

   // Get 2D rotation matrix
#ifdef _WIN32
   __declspec(dllexport)
#endif
   void opencv_get_rotation_matrix_2d(VMContext& context) try {
      APITOOLS_ARRAY_HOLDER(output_holder, 0, APITOOLS_FLOAT_ARRAY);

      const double center_x = APITools_GetFloatValue(context, 1);
      const double center_y = APITools_GetFloatValue(context, 2);
      const double angle = APITools_GetFloatValue(context, 3);
      const double scale = APITools_GetFloatValue(context, 4);
      APITOOLS_ARGS_OK;

      cv::Mat mat = cv::getRotationMatrix2D(cv::Point2f((float)center_x, (float)center_y), angle, scale);

      // Return 6 doubles (2x3 matrix flattened)
      size_t* float_array = APITools_MakeFloatArray(context, 6);
      double* float_array_buffer = reinterpret_cast<double*>(float_array + 3);
      for(int r = 0; r < 2; ++r) {
         for(int c = 0; c < 3; ++c) {
            float_array_buffer[r * 3 + c] = mat.at<double>(r, c);
         }
      }

      output_holder[0] = (size_t)float_array;
   }
   catch(const std::exception& e) {
      opencv_refused(e);
   }

   // Apply affine transformation
#ifdef _WIN32
   __declspec(dllexport)
#endif
   void opencv_warp_affine(VMContext& context) try {
      APITOOLS_OBJECT(image_obj, 1, L"API.OpenCV.Image");
      APITOOLS_ARRAY(matrix_array, 2, APITOOLS_FLOAT_ARRAY);
      const int width = (int)APITools_GetIntValue(context, 3);
      const int height = (int)APITools_GetIntValue(context, 4);
      APITOOLS_ARGS_OK;

      if(!image_obj || !matrix_array) {
         APITools_SetObjectValue(context, 0, 0);
         return;
      }

      cv::Mat image = opencv_raw_read(image_obj, context);
      if(image.empty()) {
         APITools_SetObjectValue(context, 0, 0);
         return;
      }

      // Reconstruct 2x3 matrix from Float[6]
      cv::Mat mat(2, 3, CV_64F);
      for(int r = 0; r < 2; ++r) {
         for(int c = 0; c < 3; ++c) {
            mat.at<double>(r, c) = APITools_GetFloatArrayElement(matrix_array, r * 3 + c);
         }
      }

      cv::Mat result;
      cv::warpAffine(image, result, mat, cv::Size(width, height));

      size_t* out_obj = opencv_raw_write(result, context);
      APITools_SetObjectValue(context, 0, out_obj);
   }
   catch(const std::exception& e) {
      opencv_refused(e);
   }

   // Apply perspective transformation
#ifdef _WIN32
   __declspec(dllexport)
#endif
   void opencv_warp_perspective(VMContext& context) try {
      APITOOLS_OBJECT(image_obj, 1, L"API.OpenCV.Image");
      APITOOLS_ARRAY(matrix_array, 2, APITOOLS_FLOAT_ARRAY);
      const int width = (int)APITools_GetIntValue(context, 3);
      const int height = (int)APITools_GetIntValue(context, 4);
      APITOOLS_ARGS_OK;

      if(!image_obj || !matrix_array) {
         APITools_SetObjectValue(context, 0, 0);
         return;
      }

      cv::Mat image = opencv_raw_read(image_obj, context);
      if(image.empty()) {
         APITools_SetObjectValue(context, 0, 0);
         return;
      }

      // Reconstruct 3x3 matrix from Float[9]
      cv::Mat mat(3, 3, CV_64F);
      for(int r = 0; r < 3; ++r) {
         for(int c = 0; c < 3; ++c) {
            mat.at<double>(r, c) = APITools_GetFloatArrayElement(matrix_array, r * 3 + c);
         }
      }

      cv::Mat result;
      cv::warpPerspective(image, result, mat, cv::Size(width, height));

      size_t* out_obj = opencv_raw_write(result, context);
      APITools_SetObjectValue(context, 0, out_obj);
   }
   catch(const std::exception& e) {
      opencv_refused(e);
   }

   //
   // --- Image Normalization ---
   //

   // Normalize image for neural network preprocessing
#ifdef _WIN32
   __declspec(dllexport)
#endif
   void opencv_normalize(VMContext& context) try {
      APITOOLS_ARRAY_HOLDER(output_holder, 0, APITOOLS_FLOAT_ARRAY);

      APITOOLS_OBJECT(image_obj, 1, L"API.OpenCV.Image");
      const double mean_r = APITools_GetFloatValue(context, 2);
      const double mean_g = APITools_GetFloatValue(context, 3);
      const double mean_b = APITools_GetFloatValue(context, 4);
      const double std_r = APITools_GetFloatValue(context, 5);
      const double std_g = APITools_GetFloatValue(context, 6);
      const double std_b = APITools_GetFloatValue(context, 7);
      APITOOLS_ARGS_OK;

      if(!image_obj) {
         output_holder[0] = 0;
         return;
      }

      cv::Mat image = opencv_raw_read(image_obj, context);
      if(image.empty()) {
         output_holder[0] = 0;
         return;
      }

      // Convert to float and normalize to [0, 1]
      cv::Mat float_img;
      image.convertTo(float_img, CV_32F, 1.0 / 255.0);

      // Convert BGR to RGB
      cv::cvtColor(float_img, float_img, cv::COLOR_BGR2RGB);

      // Split channels
      std::vector<cv::Mat> channels(3);
      cv::split(float_img, channels);

      // Normalize: (channel - mean) / std
      channels[0] = (channels[0] - (float)mean_r) / (float)std_r;
      channels[1] = (channels[1] - (float)mean_g) / (float)std_g;
      channels[2] = (channels[2] - (float)mean_b) / (float)std_b;

      // Flatten to CHW format. rows and cols are int: multiplying them first
      // overflows past ~716 megapixels, and the loop below would then write
      // rows * cols * 3 values into an array sized from the wrapped result.
      const size_t total = static_cast<size_t>(float_img.rows) * static_cast<size_t>(float_img.cols) * 3;
      size_t* float_array = APITools_MakeFloatArray(context, total);
      double* float_array_buffer = reinterpret_cast<double*>(float_array + 3);

      size_t offset = 0;
      for(const auto& channel : channels) {
         for(int r = 0; r < channel.rows; ++r) {
            for(int c = 0; c < channel.cols; ++c) {
               float_array_buffer[offset++] = (double)channel.at<float>(r, c);
            }
         }
      }

      output_holder[0] = (size_t)float_array;
   }
   catch(const std::exception& e) {
      opencv_refused(e);
   }

   //
   // --- Model input: what turns an image file into a tensor ---
   //
   // Each is named for what it does and takes its numbers from the caller; nothing is
   // compiled in for one model. The arithmetic is in image_input.h.
   //

   // Decodes image bytes to 8-bit BGR: gray and alpha images become three channels and the
   // EXIF orientation is applied (image_decode, which a model's input is made with too)
#ifdef _WIN32
   __declspec(dllexport)
#endif
   void opencv_load_image_color(VMContext& context) {
      APITools_SetObjectValue(context, 0, nullptr);

      APITOOLS_ARRAY(input_array, 1, APITOOLS_BYTE_ARRAY);
      const size_t input_size = APITools_GetArraySize(input_array);
      const unsigned char* input_bytes = (unsigned char*)APITools_GetArray(input_array);
      if(!input_bytes) {
         return;
      }

      try {
         cv::Mat image = image_decode(input_bytes, input_size);
         if(!image.empty()) {
            APITools_SetObjectValue(context, 0, opencv_raw_write(image, context));
         }
      }
      catch(const std::exception&) {
         // the caller gets Nil
      }
   }

   // The same, with what is transparent put over white (image_decode_on_white)
#ifdef _WIN32
   __declspec(dllexport)
#endif
   void opencv_load_image_on_white(VMContext& context) {
      APITools_SetObjectValue(context, 0, nullptr);

      APITOOLS_ARRAY(input_array, 1, APITOOLS_BYTE_ARRAY);
      const size_t input_size = APITools_GetArraySize(input_array);
      const unsigned char* input_bytes = (unsigned char*)APITools_GetArray(input_array);
      if(!input_bytes) {
         return;
      }

      try {
         cv::Mat image = image_decode_on_white(input_bytes, input_size);
         if(!image.empty()) {
            APITools_SetObjectValue(context, 0, opencv_raw_write(image, context));
         }
      }
      catch(const std::exception&) {
         // the caller gets Nil
      }
   }

   // Resizes an 8-bit image with Pillow's resampling filters (image_input.h)
#ifdef _WIN32
   __declspec(dllexport)
#endif
   void opencv_resample_image(VMContext& context) {
      APITools_SetObjectValue(context, 0, nullptr);

      APITOOLS_OBJECT(image_obj, 1, L"API.OpenCV.Image");
      const long long width = (long long)APITools_GetIntValue(context, 2);
      const long long height = (long long)APITools_GetIntValue(context, 3);
      const int filter = (int)APITools_GetIntValue(context, 4);
      APITOOLS_ARGS_OK;

      if(!image_obj || !image_size_ok(width, height)) {
         return;
      }

      try {
         cv::Mat image = opencv_raw_read(image_obj, context);
         cv::Mat result;
         if(pillow_resize(image, result, (int)width, (int)height, filter)) {
            APITools_SetObjectValue(context, 0, opencv_raw_write(result, context));
         }
      }
      catch(const std::exception&) {
         // out of memory: the caller gets Nil
      }
   }

   // Adds a border of one value around an image
#ifdef _WIN32
   __declspec(dllexport)
#endif
   void opencv_pad_image(VMContext& context) {
      APITools_SetObjectValue(context, 0, nullptr);

      APITOOLS_OBJECT(image_obj, 1, L"API.OpenCV.Image");
      const long long left = (long long)APITools_GetIntValue(context, 2);
      const long long top = (long long)APITools_GetIntValue(context, 3);
      const long long right = (long long)APITools_GetIntValue(context, 4);
      const long long bottom = (long long)APITools_GetIntValue(context, 5);
      const long long value = (long long)APITools_GetIntValue(context, 6);
      APITOOLS_ARGS_OK;

      if(!image_obj || left < 0 || top < 0 || right < 0 || bottom < 0 || left > IMAGE_MOST_SIDE || top > IMAGE_MOST_SIDE ||
         right > IMAGE_MOST_SIDE || bottom > IMAGE_MOST_SIDE || value < 0 || value > 255) {
         return;
      }

      try {
         cv::Mat image = opencv_raw_read(image_obj, context);
         if(image.empty() || image.depth() != CV_8U || !image_size_ok((long long)image.cols + left + right,
                                                                      (long long)image.rows + top + bottom)) {
            return;
         }

         cv::Mat result;
         cv::copyMakeBorder(image, result, (int)top, (int)bottom, (int)left, (int)right, cv::BORDER_CONSTANT,
                            cv::Scalar::all((double)value));
         APITools_SetObjectValue(context, 0, opencv_raw_write(result, context));
      }
      catch(const std::exception&) {
         // the caller gets Nil
      }
   }

   // An 8-bit BGR image as a model's input tensor: (pixel * scale - mean) / std in float, as
   // numpy does it for a float32 array, in the channel order and layout asked for
#ifdef _WIN32
   __declspec(dllexport)
#endif
   void opencv_image_tensor(VMContext& context) {
      APITOOLS_ARRAY_HOLDER(output_holder, 0, APITOOLS_FLOAT_ARRAY);
      output_holder[0] = 0;

      APITOOLS_OBJECT(image_obj, 1, L"API.OpenCV.Image");
      const bool rgb = APITools_GetIntValue(context, 2) != 0;
      const bool planar = APITools_GetIntValue(context, 3) != 0;
      const double scale = APITools_GetFloatValue(context, 4);
      APITOOLS_ARRAY(mean_array, 5, APITOOLS_FLOAT_ARRAY);
      APITOOLS_ARRAY(std_array, 6, APITOOLS_FLOAT_ARRAY);
      APITOOLS_ARGS_OK;

      if(!image_obj || !mean_array || !std_array || APITools_GetArraySize(mean_array) != 3 ||
         APITools_GetArraySize(std_array) != 3) {
         return;
      }
      const double* means = reinterpret_cast<const double*>(mean_array + ARRAY_HEADER_OFFSET);
      const double* stds = reinterpret_cast<const double*>(std_array + ARRAY_HEADER_OFFSET);
      const float mean[3] = { (float)means[0], (float)means[1], (float)means[2] };
      const float deviation[3] = { (float)stds[0], (float)stds[1], (float)stds[2] };
      if(!image_normalization_ok(scale, mean, deviation)) {
         return;
      }

      try {
         cv::Mat image = opencv_raw_read(image_obj, context);
         if(image.empty() || image.type() != CV_8UC3 ||
            (long long)image.rows * (long long)image.cols > IMAGE_MOST_TENSOR_PIXELS) {
            return;
         }

         const size_t pixels = (size_t)image.rows * (size_t)image.cols;
         size_t* float_array = APITools_MakeFloatArray(context, pixels * 3);
         double* out = reinterpret_cast<double*>(float_array + ARRAY_HEADER_OFFSET);
         image_tensor(image, rgb, planar, scale, mean, deviation, out);
         output_holder[0] = (size_t)float_array;
      }
      catch(const std::exception&) {
         // the caller gets Nil
      }
   }

   // Resizes planes of numbers, one after another (CHW), bicubically. This is the resize a
   // tensor of pixels gets after normalization, where an 8-bit image resize would round
   // (the Phi-3 Vision global view): OpenCV's INTER_CUBIC on floats uses the same kernel
   // and edges as torch's bicubic with align_corners=False.
#ifdef _WIN32
   __declspec(dllexport)
#endif
   void opencv_resize_planes(VMContext& context) {
      APITOOLS_ARRAY_HOLDER(output_holder, 0, APITOOLS_FLOAT_ARRAY);
      output_holder[0] = 0;

      APITOOLS_ARRAY(data_array, 1, APITOOLS_FLOAT_ARRAY);
      const long long channels = (long long)APITools_GetIntValue(context, 2);
      const long long rows = (long long)APITools_GetIntValue(context, 3);
      const long long cols = (long long)APITools_GetIntValue(context, 4);
      const long long new_rows = (long long)APITools_GetIntValue(context, 5);
      const long long new_cols = (long long)APITools_GetIntValue(context, 6);
      APITOOLS_ARGS_OK;

      if(!data_array || channels < 1 || channels > 16 || !image_size_ok(cols, rows) || !image_size_ok(new_cols, new_rows) ||
         APITools_GetArraySize(data_array) != (size_t)(channels * rows * cols)) {
         return;
      }
      const double* data = reinterpret_cast<const double*>(data_array + ARRAY_HEADER_OFFSET);

      try {
         const size_t from_pixels = (size_t)(rows * cols);
         const size_t to_pixels = (size_t)(new_rows * new_cols);
         std::vector<cv::Mat> planes;
         for(long long c = 0; c < channels; ++c) {
            cv::Mat plane((int)rows, (int)cols, CV_32F);
            float* into = plane.ptr<float>();
            for(size_t i = 0; i < from_pixels; ++i) {
               into[i] = (float)data[(size_t)c * from_pixels + i];
            }
            cv::Mat resized;
            cv::resize(plane, resized, cv::Size((int)new_cols, (int)new_rows), 0, 0, cv::INTER_CUBIC);
            planes.push_back(resized);
         }

         size_t* float_array = APITools_MakeFloatArray(context, (size_t)channels * to_pixels);
         double* out = reinterpret_cast<double*>(float_array + ARRAY_HEADER_OFFSET);
         for(long long c = 0; c < channels; ++c) {
            for(int y = 0; y < (int)new_rows; ++y) {
               const float* from = planes[(size_t)c].ptr<float>(y);
               for(int x = 0; x < (int)new_cols; ++x) {
                  out[(size_t)c * to_pixels + (size_t)y * (size_t)new_cols + (size_t)x] = from[x];
               }
            }
         }
         output_holder[0] = (size_t)float_array;
      }
      catch(const std::exception&) {
         // the caller gets Nil
      }
   }

   // The plan of an input from its two arrays (image_input.h); false when they are not them
   static bool opencv_read_plan(size_t* settings_array, size_t* factors_array, ImagePlan& plan) {
      if(!settings_array || !factors_array || APITools_GetArraySize(settings_array) != IMAGE_SETTINGS ||
         APITools_GetArraySize(factors_array) != IMAGE_FACTORS) {
         return false;
      }
      image_read_plan(reinterpret_cast<const long long*>(settings_array + ARRAY_HEADER_OFFSET),
                      reinterpret_cast<const double*>(factors_array + ARRAY_HEADER_OFFSET), plan);
      return true;
   }

   // the tensor of the input made of 'pixels', or Nil with placed->status saying why
   static void opencv_make_input(VMContext& context, cv::Mat& pixels, const ImagePlan& plan,
                                 size_t* placed_array, size_t* output_holder) {
      double* out_placed = reinterpret_cast<double*>(placed_array + ARRAY_HEADER_OFFSET);
      ImagePlaced placed = {};
      try {
         image_place(pixels, plan, placed);
         if(placed.status == IMAGE_OK) {
            const size_t count = (size_t)placed.width * (size_t)placed.height * 3;
            size_t* float_array = APITools_MakeFloatArray(context, count);
            double* out = reinterpret_cast<double*>(float_array + ARRAY_HEADER_OFFSET);
            image_tensor(pixels, plan.rgb, plan.planar, plan.scale, plan.mean, plan.deviation, out);
            output_holder[0] = (size_t)float_array;
         }
      }
      catch(const std::exception&) {
         placed.status = IMAGE_NO_TENSOR;
      }
      image_write_placed(placed, out_placed);
   }

   // A model's input made of an image file's bytes, in one call: the pixels stay out of the
   // VM's memory
#ifdef _WIN32
   __declspec(dllexport)
#endif
   void opencv_input_from_bytes(VMContext& context) {
      APITOOLS_ARRAY_HOLDER(output_holder, 0, APITOOLS_FLOAT_ARRAY);
      output_holder[0] = 0;

      APITOOLS_ARRAY(input_array, 1, APITOOLS_BYTE_ARRAY);
      APITOOLS_ARRAY(settings_array, 2, APITOOLS_INT_ARRAY);
      APITOOLS_ARRAY(factors_array, 3, APITOOLS_FLOAT_ARRAY);
      APITOOLS_ARRAY(placed_array, 4, APITOOLS_FLOAT_ARRAY);
      APITOOLS_ARGS_OK;

      ImagePlan plan = {};
      if(!input_array || !opencv_read_plan(settings_array, factors_array, plan) || !placed_array ||
         APITools_GetArraySize(placed_array) != IMAGE_PLACED) {
         return;
      }
      cv::Mat pixels = image_decode((const unsigned char*)APITools_GetArray(input_array),
                                    APITools_GetArraySize(input_array));
      opencv_make_input(context, pixels, plan, placed_array, output_holder);
   }

   // Warps an image so that the points 'from' land on the points 'to', by the similarity
   // (rotation, scale and shift) that fits them best, as face alignment does it
#ifdef _WIN32
   __declspec(dllexport)
#endif
   void opencv_align_points(VMContext& context) {
      APITools_SetObjectValue(context, 0, nullptr);

      APITOOLS_OBJECT(image_obj, 1, L"API.OpenCV.Image");
      APITOOLS_ARRAY(from_array, 2, APITOOLS_FLOAT_ARRAY);
      APITOOLS_ARRAY(to_array, 3, APITOOLS_FLOAT_ARRAY);
      const long long width = (long long)APITools_GetIntValue(context, 4);
      const long long height = (long long)APITools_GetIntValue(context, 5);
      APITOOLS_ARGS_OK;

      if(!image_obj || !from_array || !to_array || !image_size_ok(width, height)) {
         return;
      }
      const size_t count = APITools_GetArraySize(from_array);
      if(count != APITools_GetArraySize(to_array) || count < 4 || count % 2 != 0 || count > 2048) {
         return;
      }
      const double* from = reinterpret_cast<const double*>(from_array + ARRAY_HEADER_OFFSET);
      const double* to = reinterpret_cast<const double*>(to_array + ARRAY_HEADER_OFFSET);

      try {
         cv::Mat image = opencv_raw_read(image_obj, context);
         cv::Mat result;
         if(align_points(image, from, to, count / 2, (int)width, (int)height, result)) {
            APITools_SetObjectValue(context, 0, opencv_raw_write(result, context));
         }
      }
      catch(const std::exception&) {
         // the caller gets Nil
      }
   }

   //
   // --- Segmentation: class maps ---
   //
   // The arithmetic is in class_map.h.
   //

   // the numbers of an Int[] argument, copied out before anything is allocated
   static bool opencv_read_ids(const size_t* array, std::vector<int>& ids) {
      if(!array) {
         return false;
      }
      const size_t count = APITools_GetArraySize(const_cast<size_t*>(array));
      if(count > (size_t)IMAGE_MOST_PIXELS) {
         return false;
      }
      const long long* values = reinterpret_cast<const long long*>(array + ARRAY_HEADER_OFFSET);
      ids.resize(count);
      for(size_t i = 0; i < count; ++i) {
         ids[i] = values[i] < -1 || values[i] > CLASS_MAP_MOST_CLASSES ? -1 : (int)values[i];
      }
      return true;
   }

   // a new Int[] of those numbers, into the holder
   static void opencv_write_ints(VMContext& context, size_t* holder, const std::vector<int>& numbers) {
      size_t* int_array = APITools_MakeIntArray(context, numbers.size());
      long long* out = reinterpret_cast<long long*>(int_array + ARRAY_HEADER_OFFSET);
      for(size_t i = 0; i < numbers.size(); ++i) {
         out[i] = numbers[i];
      }
      holder[0] = (size_t)int_array;
   }

   // For each pixel of a picture the class that a grid of scores gives it (class_map_argmax)
#ifdef _WIN32
   __declspec(dllexport)
#endif
   void opencv_class_map(VMContext& context) {
      APITOOLS_ARRAY_HOLDER(output_holder, 0, APITOOLS_INT_ARRAY);
      output_holder[0] = 0;

      APITOOLS_ARRAY(score_array, 1, APITOOLS_FLOAT_ARRAY);
      const long long classes = (long long)APITools_GetIntValue(context, 2);
      const long long rows = (long long)APITools_GetIntValue(context, 3);
      const long long columns = (long long)APITools_GetIntValue(context, 4);
      const bool planar = APITools_GetIntValue(context, 5) != 0;
      const long long width = (long long)APITools_GetIntValue(context, 6);
      const long long height = (long long)APITools_GetIntValue(context, 7);
      const double step_x = APITools_GetFloatValue(context, 8);
      const double start_x = APITools_GetFloatValue(context, 9);
      const double step_y = APITools_GetFloatValue(context, 10);
      const double start_y = APITools_GetFloatValue(context, 11);
      const bool half = APITools_GetIntValue(context, 12) != 0;
      APITOOLS_ARGS_OK;

      if(!score_array || !image_size_ok(width, height)) {
         return;
      }
      const size_t count = APITools_GetArraySize(score_array);
      const double* scores = reinterpret_cast<const double*>(score_array + ARRAY_HEADER_OFFSET);

      try {
         std::vector<int> ids;
         if(class_map_argmax(scores, count, classes, rows, columns, planar, (int)width, (int)height, step_x, start_x,
                             step_y, start_y, half, ids)) {
            opencv_write_ints(context, output_holder, ids);
         }
      }
      catch(const std::exception&) {
         // out of memory: the caller gets Nil
      }
   }

   // A picture with the colors of a class map over it
#ifdef _WIN32
   __declspec(dllexport)
#endif
   void opencv_paint_class_map(VMContext& context) {
      APITools_SetObjectValue(context, 0, nullptr);

      APITOOLS_OBJECT(image_obj, 1, L"API.OpenCV.Image");
      APITOOLS_ARRAY(id_array, 2, APITOOLS_INT_ARRAY);
      const double opacity = APITools_GetFloatValue(context, 3);
      APITOOLS_ARGS_OK;

      if(!image_obj) {
         return;
      }

      try {
         std::vector<int> ids;
         if(!opencv_read_ids(id_array, ids)) {
            return;
         }
         cv::Mat image = opencv_raw_read(image_obj, context);
         cv::Mat result;
         if(class_map_paint(image, ids, opacity, result)) {
            APITools_SetObjectValue(context, 0, opencv_raw_write(result, context));
         }
      }
      catch(const std::exception&) {
         // the caller gets Nil
      }
   }

   // The outlines of one class of a class map
#ifdef _WIN32
   __declspec(dllexport)
#endif
   void opencv_class_outlines(VMContext& context) {
      APITOOLS_ARRAY_HOLDER(output_holder, 0, APITOOLS_INT_ARRAY);
      output_holder[0] = 0;

      APITOOLS_ARRAY(id_array, 1, APITOOLS_INT_ARRAY);
      const long long width = (long long)APITools_GetIntValue(context, 2);
      const long long height = (long long)APITools_GetIntValue(context, 3);
      const long long id = (long long)APITools_GetIntValue(context, 4);
      const double epsilon = APITools_GetFloatValue(context, 5);
      APITOOLS_ARGS_OK;

      if(!image_size_ok(width, height) || id < 0 || id > CLASS_MAP_MOST_CLASSES) {
         return;
      }

      try {
         std::vector<int> ids;
         std::vector<int> outlines;
         if(opencv_read_ids(id_array, ids) &&
            class_map_outlines(ids, (int)width, (int)height, (int)id, epsilon, outlines)) {
            opencv_write_ints(context, output_holder, outlines);
         }
      }
      catch(const std::exception&) {
         // the caller gets Nil
      }
   }
}
