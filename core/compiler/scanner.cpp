/**************************************************************************
 * Language scanner.
 *
 * Copyright (c) 2025, Randy Hollines
 * All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions are met:
 *
 * - Redistributions of source code must retain the above copyright
 * notice, this list of conditions and the following disclaimer.
 * - Redistributions in binary form must reproduce the above copyright
 * notice, this list of conditions and the following disclaimer in
 * the documentation and/or other materials provided with the distribution.
 * - Neither the name of the Objeck team nor the names of its
 * contributors may be used to endorse or promote products derived
 * from this software without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
 * "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
 * LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR
 * A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT
 * OWNER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
 * SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED
 * TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR
 *  PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF
 * LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING
 * NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS
 * SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 ***************************************************************************/

#include "scanner.h"
#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstdint>
#include <cwchar>
#include <random>
#include <stdexcept>

#define EOB L'\0'

/****************************
 * Scanner constructor
 ****************************/
Scanner::Scanner(std::wstring f, bool a, const std::wstring c)
{
  // copy file name
  alt_syntax = a;
  cur_char = L'\0';

  // create tokens
  for(int i = 0; i < LOOK_AHEAD; ++i) {
    tokens[i] = new Token;
  }
  
  // load identifiers into map
  LoadKeywords();
  
  // read file into memory
  if(!c.empty()) {
    filename = f;
    buffer_pos = 0;
    is_first_token = true;
    buffer_size = c.size() + 1;
    buffer = new wchar_t[buffer_size];
#ifdef _WIN32
    wcscpy_s(buffer, buffer_size, c.c_str());
#else
    wcscpy(buffer, c.c_str());
#endif
    
#ifdef _DEBUG
    GetLogger() << L"---------- Source (inline) ---------" << std::endl;
    GetLogger() << buffer << std::endl;
#endif
  }
  else {
    filename = f;
    ReadFile();
  }
  // set line number to 1
  line_nbr = 1;
  line_pos = 1;
}

/****************************
 * Scanner destructor
 ****************************/
Scanner::~Scanner()
{
  // delete buffer
  if(buffer) {
    delete[] buffer;
    buffer = nullptr;
  }
  // delete token array
  for(int i = 0; i < LOOK_AHEAD; ++i) {
    delete tokens[i];
    tokens[i] = nullptr;
  }
}

/****************************
 * Loads language keywords
 ****************************/
void Scanner::LoadKeywords()
{
  ident_map[L"and"] = TOKEN_AND_ID;
  ident_map[L"not"] = TOKEN_NOT_ID;
  ident_map[L"or"] = TOKEN_OR_ID;
  ident_map[L"xor"] = TOKEN_XOR_ID;
  ident_map[L"virtual"] = TOKEN_VIRTUAL_ID;
  ident_map[L"if"] = TOKEN_IF_ID;
  ident_map[L"else"] = TOKEN_ELSE_ID;
  ident_map[L"do"] = TOKEN_DO_ID;
  ident_map[L"while"] = TOKEN_WHILE_ID;
  ident_map[L"break"] = TOKEN_BREAK_ID;
  ident_map[L"continue"] = TOKEN_CONTINUE_ID;
  ident_map[L"use"] = TOKEN_USE_ID;
  ident_map[L"bundle"] = TOKEN_BUNDLE_ID;
  ident_map[L"native"] = TOKEN_NATIVE_ID;
  ident_map[L"static"] = TOKEN_STATIC_ID;
  ident_map[L"public"] = TOKEN_PUBLIC_ID;
  ident_map[L"private"] = TOKEN_PRIVATE_ID;
  ident_map[L"class"] = TOKEN_CLASS_ID;
  ident_map[L"record"] = TOKEN_RECORD_ID;
  ident_map[L"interface"] = TOKEN_INTERFACE_ID;
  ident_map[L"alias"] = TOKEN_ALIAS_ID;
  ident_map[L"readonly"] = TOKEN_READONLY_ID;
  ident_map[L"implements"] = TOKEN_IMPLEMENTS_ID;
  ident_map[L"function"] = TOKEN_FUNCTION_ID;
  ident_map[L"method"] = TOKEN_METHOD_ID;
  ident_map[L"select"] = TOKEN_SELECT_ID;
  ident_map[L"other"] = TOKEN_OTHER_ID;
  ident_map[L"enum"] = TOKEN_ENUM_ID;
  ident_map[L"consts"] = TOKEN_CONSTS_ID;
  ident_map[L"for"] = TOKEN_FOR_ID;
  ident_map[L"each"] = TOKEN_EACH_ID;
  ident_map[L"in"] = TOKEN_IN_ID;
  ident_map[L"reverse"] = TOKEN_REVERSE_ID;
  ident_map[L"label"] = TOKEN_LABEL_ID;
  ident_map[L"return"] = TOKEN_RETURN_ID;
  ident_map[L"leaving"] = TOKEN_LEAVING_ID;
  ident_map[L"Byte"] = TOKEN_BYTE_ID;
  ident_map[L"Int"] = TOKEN_INT_ID;
  ident_map[L"Parent"] = TOKEN_PARENT_ID;
  ident_map[L"from"] = TOKEN_FROM_ID;
  ident_map[L"Float"] = TOKEN_FLOAT_ID;
  ident_map[L"Char"] = TOKEN_CHAR_ID;
  ident_map[L"Bool"] = TOKEN_BOOLEAN_ID;
  ident_map[L"true"] = TOKEN_TRUE_ID;
  ident_map[L"false"] = TOKEN_FALSE_ID;
  ident_map[L"New"] = TOKEN_NEW_ID;
  ident_map[L"Nil"] = TOKEN_NIL_ID;
  ident_map[L"As"] = TOKEN_AS_ID;
  ident_map[L"TypeOf"] = TOKEN_TYPE_OF_ID;
  ident_map[L"critical"] = TOKEN_CRITICAL_ID;
#ifdef _SYSTEM
  ident_map[L"S2I"] = S2I;
  ident_map[L"S2F"] = S2F;
  ident_map[L"I2S"] = I2S;
  ident_map[L"F2S"] = F2S;
  ident_map[L"LOAD_ARY_SIZE"] = LOAD_ARY_SIZE;
  ident_map[L"CPY_BYTE_ARY"] = CPY_BYTE_ARY;
  ident_map[L"CPY_CHAR_ARY"] = CPY_CHAR_ARY;
  ident_map[L"CPY_INT_ARY"] = CPY_INT_ARY;
  ident_map[L"CPY_FLOAT_ARY"] = CPY_FLOAT_ARY;
  ident_map[L"ZERO_BYTE_ARY"] = ZERO_BYTE_ARY;
  ident_map[L"ZERO_CHAR_ARY"] = ZERO_CHAR_ARY;
  ident_map[L"ZERO_INT_ARY"] = ZERO_INT_ARY;
  ident_map[L"ZERO_FLOAT_ARY"] = ZERO_FLOAT_ARY;
  ident_map[L"FLOR_FLOAT"] = FLOR_FLOAT;
  ident_map[L"CEIL_FLOAT"] = CEIL_FLOAT;
  ident_map[L"TRUNC_FLOAT"] = TRUNC_FLOAT;
  ident_map[L"SIN_FLOAT"] = SIN_FLOAT;
  ident_map[L"COS_FLOAT"] = COS_FLOAT;
  ident_map[L"TAN_FLOAT"] = TAN_FLOAT;
  ident_map[L"ASIN_FLOAT"] = ASIN_FLOAT;
  ident_map[L"ACOS_FLOAT"] = ACOS_FLOAT;
  ident_map[L"ATAN_FLOAT"] = ATAN_FLOAT;
  ident_map[L"LOG2_FLOAT"] = LOG2_FLOAT;
  ident_map[L"CBRT_FLOAT"] = CBRT_FLOAT;
  ident_map[L"ATAN2_FLOAT"] = ATAN2_FLOAT;
  ident_map[L"ACOSH_FLOAT"] = ACOSH_FLOAT;
  ident_map[L"ASINH_FLOAT"] = ASINH_FLOAT;
  ident_map[L"ATANH_FLOAT"] = ATANH_FLOAT;
  ident_map[L"COSH_FLOAT"] = COSH_FLOAT;
  ident_map[L"SINH_FLOAT"] = SINH_FLOAT;
  ident_map[L"TANH_FLOAT"] = TANH_FLOAT;
  ident_map[L"MOD_FLOAT"] = MOD_FLOAT;
  ident_map[L"LOG_FLOAT"] = LOG_FLOAT;
  ident_map[L"ROUND_FLOAT"] = ROUND_FLOAT;
  ident_map[L"EXP_FLOAT"] = EXP_FLOAT;
  ident_map[L"LOG10_FLOAT"] = LOG10_FLOAT;
  ident_map[L"POW_FLOAT"] = POW_FLOAT;
  ident_map[L"SQRT_FLOAT"] = SQRT_FLOAT;
  ident_map[L"GAMMA_FLOAT"] = GAMMA_FLOAT;
  ident_map[L"RAND_FLOAT"] = RAND_FLOAT;
  ident_map[L"NAN_INT"] = NAN_INT;
  ident_map[L"INF_INT"] = INF_INT;
  ident_map[L"NEG_INF_INT"] = NEG_INF_INT;
  ident_map[L"NAN_FLOAT"] = NAN_FLOAT;
  ident_map[L"INF_FLOAT"] = INF_FLOAT;
  ident_map[L"NEG_INF_FLOAT"] = NEG_INF_FLOAT;
  ident_map[L"LOAD_CLS_INST_ID"] = LOAD_CLS_INST_ID;
  ident_map[L"STRING_HASH_ID"] = STRING_HASH_ID;
  ident_map[L"LOAD_CLS_BY_INST"] = LOAD_CLS_BY_INST;
  ident_map[L"LOAD_NEW_OBJ_INST"] = LOAD_NEW_OBJ_INST;
  ident_map[L"LOAD_INST_UID"] = LOAD_INST_UID;
  ident_map[L"LOAD_MULTI_ARY_SIZE"] = LOAD_MULTI_ARY_SIZE;
  // standard i/o
  ident_map[L"STD_IN_STRING"] = STD_IN_STRING;
  ident_map[L"STD_OUT_BOOL"] = STD_OUT_BOOL;
  ident_map[L"STD_OUT_BYTE"] = STD_OUT_BYTE;
  ident_map[L"STD_OUT_CHAR"] = STD_OUT_CHAR;
  ident_map[L"STD_OUT_INT"] = STD_OUT_INT;
  ident_map[L"STD_OUT_FLOAT"] = STD_OUT_FLOAT;
	ident_map[L"STD_INT_FMT"] = STD_INT_FMT;
	ident_map[L"STD_FLOAT_FMT"] = STD_FLOAT_FMT;
	ident_map[L"STD_FLOAT_PER"] = STD_FLOAT_PER;
	ident_map[L"STD_WIDTH"] = STD_WIDTH;
	ident_map[L"STD_FILL"] = STD_FILL;
  ident_map[L"STD_OUT_STRING"] = STD_OUT_STRING;
  ident_map[L"STD_OUT_BYTE_ARY_LEN"] = STD_OUT_BYTE_ARY_LEN;
  ident_map[L"STD_OUT_CHAR_ARY_LEN"] = STD_OUT_CHAR_ARY_LEN;
  ident_map[L"STD_IN_BYTE_ARY_LEN"] = STD_IN_BYTE_ARY_LEN;
  ident_map[L"STD_IN_CHAR_ARY_LEN"] = STD_IN_CHAR_ARY_LEN;
  // standard error i/o
  ident_map[L"STD_ERR_BOOL"] = STD_ERR_BOOL;
  ident_map[L"STD_ERR_BYTE"] = STD_ERR_BYTE;
  ident_map[L"STD_ERR_CHAR"] = STD_ERR_CHAR;
  ident_map[L"STD_ERR_INT"] = STD_ERR_INT;
  ident_map[L"STD_ERR_FLOAT"] = STD_ERR_FLOAT;
  ident_map[L"STD_ERR_STRING"] = STD_ERR_STRING;
  ident_map[L"STD_ERR_CHAR_ARY"] = STD_ERR_CHAR_ARY;
  ident_map[L"STD_ERR_BYTE_ARY"] = STD_ERR_BYTE_ARY;
  ident_map[L"STD_FLUSH"] = STD_FLUSH;
  ident_map[L"STD_ERR_FLUSH"] = STD_ERR_FLUSH;  
  // compression
  ident_map[L"COMPRESS_ZLIB_BYTES"] = COMPRESS_ZLIB_BYTES;
  ident_map[L"UNCOMPRESS_ZLIB_BYTES"] = UNCOMPRESS_ZLIB_BYTES;
  ident_map[L"COMPRESS_GZIP_BYTES"] = COMPRESS_GZIP_BYTES;
  ident_map[L"UNCOMPRESS_GZIP_BYTES"] = UNCOMPRESS_GZIP_BYTES;
  ident_map[L"COMPRESS_DEFLATE_BYTES"] = COMPRESS_DEFLATE_BYTES;
  ident_map[L"UNCOMPRESS_DEFLATE_BYTES"] = UNCOMPRESS_DEFLATE_BYTES;
  ident_map[L"CRC32_BYTES"] = CRC32_BYTES;
  // file i/o
  ident_map[L"FILE_OPEN_READ"] = FILE_OPEN_READ;
  ident_map[L"FILE_OPEN_APPEND"] = FILE_OPEN_APPEND;
  ident_map[L"FILE_CLOSE"] = FILE_CLOSE;
  ident_map[L"FILE_FLUSH"] = FILE_FLUSH;
  ident_map[L"FILE_IN_BYTE"] = FILE_IN_BYTE;
  ident_map[L"FILE_IN_BYTE_ARY"] = FILE_IN_BYTE_ARY;
  ident_map[L"FILE_IN_CHAR_ARY"] = FILE_IN_CHAR_ARY;
  ident_map[L"FILE_IN_STRING"] = FILE_IN_STRING;
  ident_map[L"FILE_OUT_BYTE"] = FILE_OUT_BYTE;
  ident_map[L"FILE_OUT_BYTE_ARY"] = FILE_OUT_BYTE_ARY;
  ident_map[L"FILE_OUT_CHAR_ARY"] = FILE_OUT_CHAR_ARY;
  ident_map[L"FILE_OPEN_WRITE"] = FILE_OPEN_WRITE;
  ident_map[L"FILE_OPEN_READ_WRITE"] = FILE_OPEN_READ_WRITE;
  ident_map[L"FILE_OUT_BYTE"] = FILE_OUT_BYTE;
  ident_map[L"FILE_OUT_STRING"] = FILE_OUT_STRING;
  ident_map[L"FILE_EXISTS"] = FILE_EXISTS;
  ident_map[L"FILE_CAN_READ_ONLY"] = FILE_CAN_READ_ONLY;
  ident_map[L"FILE_CAN_WRITE_ONLY"] = FILE_CAN_WRITE_ONLY;
  ident_map[L"FILE_CAN_READ_WRITE"] = FILE_CAN_READ_WRITE;
  ident_map[L"FILE_SIZE"] = FILE_SIZE;
  ident_map[L"FILE_FULL_PATH"] = FILE_FULL_PATH;
  ident_map[L"FILE_TEMP_NAME"] = FILE_TEMP_NAME;
  ident_map[L"FILE_SEEK"] = FILE_SEEK;
  ident_map[L"FILE_EOF"] = FILE_EOF;
  ident_map[L"FILE_REWIND"] = FILE_REWIND;
  ident_map[L"FILE_IS_OPEN"] = FILE_IS_OPEN;
  ident_map[L"FILE_DELETE"] = FILE_DELETE;
  ident_map[L"FILE_RENAME"] = FILE_RENAME;
  ident_map[L"FILE_COPY"] = FILE_COPY;
  ident_map[L"PIPE_OPEN"] = PIPE_OPEN;
  ident_map[L"PIPE_CREATE"] = PIPE_CREATE;
  ident_map[L"PIPE_IN_BYTE"] = PIPE_IN_BYTE;
  ident_map[L"PIPE_OUT_BYTE"] = PIPE_OUT_BYTE;
  ident_map[L"PIPE_IN_BYTE_ARY"] = PIPE_IN_BYTE_ARY;
  ident_map[L"PIPE_IN_CHAR_ARY"] = PIPE_IN_CHAR_ARY;
  ident_map[L"PIPE_OUT_BYTE_ARY"] = PIPE_OUT_BYTE_ARY;
  ident_map[L"PIPE_OUT_CHAR_ARY"] = PIPE_OUT_CHAR_ARY;
  ident_map[L"PIPE_IN_STRING"] = PIPE_IN_STRING;
  ident_map[L"PIPE_OUT_STRING"] = PIPE_OUT_STRING;
  ident_map[L"PIPE_CLOSE"] = PIPE_CLOSE;
  ident_map[L"DIR_CREATE"] = DIR_CREATE;
  ident_map[L"DIR_SLASH"] = DIR_SLASH;
  ident_map[L"DIR_EXISTS"] = DIR_EXISTS;
  ident_map[L"DIR_COPY"] = DIR_COPY;
  ident_map[L"DIR_LIST"] = DIR_LIST;
  ident_map[L"DIR_DELETE"] = DIR_DELETE;
  ident_map[L"DIR_GET_CUR"] = DIR_GET_CUR;
  ident_map[L"DIR_SET_CUR"] = DIR_SET_CUR;
  ident_map[L"SYM_LINK_CREATE"] = SYM_LINK_CREATE;
  ident_map[L"SYM_LINK_COPY"] = SYM_LINK_COPY;
  ident_map[L"SYM_LINK_LOC"] = SYM_LINK_LOC;
  ident_map[L"SYM_LINK_EXISTS"] = SYM_LINK_EXISTS;
  ident_map[L"HARD_LINK_CREATE"] = HARD_LINK_CREATE;
  ident_map[L"ASYNC_MTHD_CALL"] = ASYNC_MTHD_CALL;
  ident_map[L"EXT_LIB_LOAD"] = EXT_LIB_LOAD;
  ident_map[L"EXT_LIB_UNLOAD"] = EXT_LIB_UNLOAD;
  ident_map[L"EXT_LIB_FUNC_CALL"] = EXT_LIB_FUNC_CALL;
  ident_map[L"THREAD_MUTEX"] = THREAD_MUTEX;
  ident_map[L"THREAD_SLEEP"] = THREAD_SLEEP;
  ident_map[L"THREAD_JOIN"] = THREAD_JOIN;
  ident_map[L"BYTES_TO_UNICODE"] = BYTES_TO_UNICODE;
  ident_map[L"UNICODE_TO_BYTES"] = UNICODE_TO_BYTES;
  ident_map[L"SYS_TIME"] = SYS_TIME;
  ident_map[L"GMT_TIME"] = GMT_TIME;
  ident_map[L"FILE_CREATE_TIME"] = FILE_CREATE_TIME;
  ident_map[L"FILE_MODIFIED_TIME"] = FILE_MODIFIED_TIME;
  ident_map[L"FILE_ACCESSED_TIME"] = FILE_ACCESSED_TIME;
  ident_map[L"FILE_ACCOUNT_OWNER"] = FILE_ACCOUNT_OWNER;
  ident_map[L"FILE_GROUP_OWNER"] = FILE_GROUP_OWNER;
  ident_map[L"DATE_TIME_SET_1"] = DATE_TIME_SET_1;
  ident_map[L"DATE_TIME_SET_2"] = DATE_TIME_SET_2;
  ident_map[L"DATE_TIME_ADD_DAYS"] = DATE_TIME_ADD_DAYS;
  ident_map[L"DATE_TIME_ADD_HOURS"] = DATE_TIME_ADD_HOURS;
  ident_map[L"DATE_TIME_ADD_MINS"] = DATE_TIME_ADD_MINS;
  ident_map[L"DATE_TIME_ADD_SECS"] = DATE_TIME_ADD_SECS; 
  ident_map[L"DATE_TO_UNIX_TIME"] = DATE_TO_UNIX_TIME;
  ident_map[L"DATE_FROM_UNIX_GMT_TIME"] = DATE_FROM_UNIX_GMT_TIME;
  ident_map[L"DATE_FROM_UNIX_LOCAL_TIME"] = DATE_FROM_UNIX_LOCAL_TIME;
  ident_map[L"GET_PLTFRM"] = GET_PLTFRM;
  ident_map[L"GET_UUID"] = GET_UUID;
  ident_map[L"GET_VERSION"] = GET_VERSION;
  ident_map[L"GET_SYS_PROP"] = GET_SYS_PROP;
  ident_map[L"SET_SYS_PROP"] = SET_SYS_PROP;
  ident_map[L"GET_SYS_ENV"] = GET_SYS_ENV;
  ident_map[L"SET_SYS_ENV"] = SET_SYS_ENV;
  ident_map[L"ASSERT_TRUE"] = ASSERT_TRUE;
  ident_map[L"SYS_CMD"] = SYS_CMD;
  ident_map[L"SYS_CMD_OUT"] = SYS_CMD_OUT;
  ident_map[L"SET_SIGNAL"] = SET_SIGNAL;
  ident_map[L"RAISE_SIGNAL"] = RAISE_SIGNAL;
  ident_map[L"EXIT"] = EXIT;
  ident_map[L"TIMER_START"] = TIMER_START;
  ident_map[L"TIMER_END"] =  TIMER_END;
  ident_map[L"TIMER_ELAPSED"] =  TIMER_ELAPSED;
  ident_map[L"SOCK_TCP_CONNECT"] = SOCK_TCP_CONNECT;
  ident_map[L"SOCK_TCP_IS_CONNECTED"] = SOCK_TCP_IS_CONNECTED;
  ident_map[L"SOCK_TCP_BIND"] = SOCK_TCP_BIND;
  ident_map[L"SOCK_UDP_CREATE"] = SOCK_UDP_CREATE;
  ident_map[L"SOCK_UDP_BIND"] = SOCK_UDP_BIND;
  ident_map[L"SOCK_UDP_CLOSE"] = SOCK_UDP_CLOSE;
  ident_map[L"SOCK_UDP_IN_BYTE"] = SOCK_UDP_IN_BYTE;
  ident_map[L"SOCK_UDP_IN_BYTE_ARY"] = SOCK_UDP_IN_BYTE_ARY;
  ident_map[L"SOCK_UDP_IN_CHAR_ARY"] = SOCK_UDP_IN_CHAR_ARY;
  ident_map[L"SOCK_UDP_OUT_BYTE"] = SOCK_UDP_OUT_BYTE;
  ident_map[L"SOCK_UDP_OUT_BYTE_ARY"] = SOCK_UDP_OUT_BYTE_ARY;
  ident_map[L"SOCK_UDP_OUT_CHAR_ARY"] = SOCK_UDP_OUT_CHAR_ARY;
  ident_map[L"SOCK_UDP_IN_STRING"] = SOCK_UDP_IN_STRING;
  ident_map[L"SOCK_UDP_OUT_STRING"] = SOCK_UDP_OUT_STRING;
  ident_map[L"SOCK_TCP_SSL_LISTEN"] = SOCK_TCP_SSL_LISTEN;
  ident_map[L"SOCK_TCP_SSL_ACCEPT"] = SOCK_TCP_SSL_ACCEPT;
  ident_map[L"SOCK_TCP_SSL_SELECT"] = SOCK_TCP_SSL_SELECT;
  ident_map[L"SOCK_TCP_SSL_ERROR"] = SOCK_TCP_SSL_ERROR;
  ident_map[L"SOCK_IP_ERROR"] = SOCK_IP_ERROR;
  ident_map[L"SOCK_TCP_SSL_SRV_CLOSE"] = SOCK_TCP_SSL_SRV_CLOSE;
  ident_map[L"SOCK_TCP_SSL_SRV_CERT"] = SOCK_TCP_SSL_SRV_CERT;
  ident_map[L"SOCK_TCP_LISTEN"] = SOCK_TCP_LISTEN;
  ident_map[L"SOCK_TCP_ACCEPT"] = SOCK_TCP_ACCEPT;
  ident_map[L"SOCK_TCP_SELECT"] = SOCK_TCP_SELECT;
  ident_map[L"SOCK_TCP_CLOSE"] = SOCK_TCP_CLOSE;
  ident_map[L"SOCK_TCP_IN_BYTE"] = SOCK_TCP_IN_BYTE;
  ident_map[L"SOCK_TCP_IN_BYTE_ARY"] = SOCK_TCP_IN_BYTE_ARY;
  ident_map[L"SOCK_TCP_IN_CHAR_ARY"] = SOCK_TCP_IN_CHAR_ARY;
  ident_map[L"SOCK_TCP_OUT_STRING"] = SOCK_TCP_OUT_STRING;
  ident_map[L"SOCK_TCP_IN_STRING"] = SOCK_TCP_IN_STRING;
  ident_map[L"SOCK_TCP_OUT_BYTE"] = SOCK_TCP_OUT_BYTE;
  ident_map[L"SOCK_TCP_OUT_BYTE_ARY"] = SOCK_TCP_OUT_BYTE_ARY;
  ident_map[L"SOCK_TCP_OUT_CHAR_ARY"] = SOCK_TCP_OUT_CHAR_ARY;
  ident_map[L"SOCK_TCP_HOST_NAME"] = SOCK_TCP_HOST_NAME;
  ident_map[L"SOCK_TCP_RESOLVE_NAME"] = SOCK_TCP_RESOLVE_NAME;
  ident_map[L"SOCK_TCP_SSL_CONNECT"] = SOCK_TCP_SSL_CONNECT;
  ident_map[L"SOCK_TCP_SSL_ISSUER"] = SOCK_TCP_SSL_ISSUER;
  ident_map[L"SOCK_TCP_SSL_SUBJECT"] = SOCK_TCP_SSL_SUBJECT;
  ident_map[L"SOCK_TCP_SSL_CLOSE"] = SOCK_TCP_SSL_CLOSE;
  ident_map[L"SOCK_TCP_SSL_IN_BYTE"] = SOCK_TCP_SSL_IN_BYTE;
  ident_map[L"SOCK_TCP_SSL_IN_BYTE_ARY"] = SOCK_TCP_SSL_IN_BYTE_ARY;
  ident_map[L"SOCK_TCP_SSL_IN_CHAR_ARY"] = SOCK_TCP_SSL_IN_CHAR_ARY;
  ident_map[L"SOCK_TCP_SSL_OUT_STRING"] = SOCK_TCP_SSL_OUT_STRING;
  ident_map[L"SOCK_TCP_SSL_IN_STRING"] = SOCK_TCP_SSL_IN_STRING;
  ident_map[L"SOCK_TCP_SSL_OUT_BYTE"] = SOCK_TCP_SSL_OUT_BYTE;
  ident_map[L"SOCK_TCP_SSL_OUT_BYTE_ARY"] = SOCK_TCP_SSL_OUT_BYTE_ARY;
  ident_map[L"SOCK_TCP_SSL_OUT_CHAR_ARY"] = SOCK_TCP_SSL_OUT_CHAR_ARY;
  ident_map[L"SOCK_DTLS_CONNECT"] = SOCK_DTLS_CONNECT;
  ident_map[L"SOCK_DTLS_CLOSE"] = SOCK_DTLS_CLOSE;
  ident_map[L"SOCK_DTLS_ISSUER"] = SOCK_DTLS_ISSUER;
  ident_map[L"SOCK_DTLS_SUBJECT"] = SOCK_DTLS_SUBJECT;
  ident_map[L"SOCK_DTLS_SELECT"] = SOCK_DTLS_SELECT;
  ident_map[L"SOCK_DTLS_ERROR"] = SOCK_DTLS_ERROR;
  ident_map[L"SOCK_DTLS_IN_BYTE"] = SOCK_DTLS_IN_BYTE;
  ident_map[L"SOCK_DTLS_IN_BYTE_ARY"] = SOCK_DTLS_IN_BYTE_ARY;
  ident_map[L"SOCK_DTLS_IN_CHAR_ARY"] = SOCK_DTLS_IN_CHAR_ARY;
  ident_map[L"SOCK_DTLS_IN_STRING"] = SOCK_DTLS_IN_STRING;
  ident_map[L"SOCK_DTLS_OUT_BYTE"] = SOCK_DTLS_OUT_BYTE;
  ident_map[L"SOCK_DTLS_OUT_BYTE_ARY"] = SOCK_DTLS_OUT_BYTE_ARY;
  ident_map[L"SOCK_DTLS_OUT_CHAR_ARY"] = SOCK_DTLS_OUT_CHAR_ARY;
  ident_map[L"SOCK_DTLS_OUT_STRING"] = SOCK_DTLS_OUT_STRING;
  ident_map[L"SOCK_DTLS_LISTEN"] = SOCK_DTLS_LISTEN;
  ident_map[L"SOCK_DTLS_ACCEPT"] = SOCK_DTLS_ACCEPT;
  ident_map[L"SOCK_DTLS_SRV_CERT"] = SOCK_DTLS_SRV_CERT;
  ident_map[L"SOCK_DTLS_SRV_CLOSE"] = SOCK_DTLS_SRV_CLOSE;
  ident_map[L"SOCK_TCP_SET_KEEPALIVE"] = SOCK_TCP_SET_KEEPALIVE;
  ident_map[L"SOCK_TCP_SET_NODELAY"] = SOCK_TCP_SET_NODELAY;
  ident_map[L"SOCK_TCP_SET_RECV_TIMEOUT"] = SOCK_TCP_SET_RECV_TIMEOUT;
  ident_map[L"SOCK_TCP_SET_SEND_TIMEOUT"] = SOCK_TCP_SET_SEND_TIMEOUT;
  ident_map[L"SOCK_TCP_SET_CONN_TIMEOUT"] = SOCK_TCP_SET_CONN_TIMEOUT;
  ident_map[L"SOCK_TCP_SET_RCVBUF"] = SOCK_TCP_SET_RCVBUF;
  ident_map[L"SOCK_TCP_SET_SNDBUF"] = SOCK_TCP_SET_SNDBUF;
  ident_map[L"SOCK_TCP_SSL_SET_KEEPALIVE"] = SOCK_TCP_SSL_SET_KEEPALIVE;
  ident_map[L"SOCK_TCP_SSL_SET_NODELAY"] = SOCK_TCP_SSL_SET_NODELAY;
  ident_map[L"SOCK_TCP_SSL_SET_RECV_TIMEOUT"] = SOCK_TCP_SSL_SET_RECV_TIMEOUT;
  ident_map[L"SOCK_TCP_SSL_SET_SEND_TIMEOUT"] = SOCK_TCP_SSL_SET_SEND_TIMEOUT;
  ident_map[L"SOCK_TCP_SSL_SET_RCVBUF"] = SOCK_TCP_SSL_SET_RCVBUF;
  ident_map[L"SOCK_TCP_SSL_SET_SNDBUF"] = SOCK_TCP_SSL_SET_SNDBUF;
  ident_map[L"SOCK_TCP_SSL_SET_MIN_TLS"] = SOCK_TCP_SSL_SET_MIN_TLS;
  ident_map[L"SOCK_TCP_SSL_SET_VERIFY_PEER"] = SOCK_TCP_SSL_SET_VERIFY_PEER;
  ident_map[L"SOCK_TCP_SSL_GET_FINGERPRINT"] = SOCK_TCP_SSL_GET_FINGERPRINT;
  ident_map[L"HTTP2_CONNECT"] = HTTP2_CONNECT;
  ident_map[L"HTTP2_REQUEST"] = HTTP2_REQUEST;
  ident_map[L"HTTP2_REQUEST_HDRS"] = HTTP2_REQUEST_HDRS;
  ident_map[L"HTTP2_CLOSE"] = HTTP2_CLOSE;
  ident_map[L"HTTP3_CONNECT"] = HTTP3_CONNECT;
  ident_map[L"HTTP3_REQUEST"] = HTTP3_REQUEST;
  ident_map[L"HTTP3_REQUEST_HDRS"] = HTTP3_REQUEST_HDRS;
  ident_map[L"HTTP3_CLOSE"] = HTTP3_CLOSE;
  ident_map[L"FLOAT_TO_STR_PREC"] = FLOAT_TO_STR_PREC;
  ident_map[L"FILE_IN_LINE"] = FILE_IN_LINE;
  ident_map[L"COND_NEW"] = COND_NEW;
  ident_map[L"COND_WAIT"] = COND_WAIT;
  ident_map[L"COND_SIGNAL"] = COND_SIGNAL;
  ident_map[L"RUNTIME_GET_ERROR"] = RUNTIME_GET_ERROR;
  ident_map[L"RUNTIME_GET_ERROR_KIND"] = RUNTIME_GET_ERROR_KIND;
  ident_map[L"RUNTIME_CLEAR_ERROR"] = RUNTIME_CLEAR_ERROR;
  ident_map[L"RUNTIME_RAISE"] = RUNTIME_RAISE;
  ident_map[L"RUNTIME_GET_LAST_ERROR"] = RUNTIME_GET_LAST_ERROR;
  ident_map[L"ARY_COPY"] = ARY_COPY;
  ident_map[L"ARY_FILL_INT"] = ARY_FILL_INT;
  ident_map[L"ARY_FILL_FLOAT"] = ARY_FILL_FLOAT;
  ident_map[L"FLOAT_TO_STR_SHORT"] = FLOAT_TO_STR_SHORT;
  ident_map[L"DESERL_BOOL_ARY"] = DESERL_BOOL_ARY;
  ident_map[L"ARY_TO_BYTES"] = ARY_TO_BYTES;
  ident_map[L"BYTES_TO_ARY"] = BYTES_TO_ARY;
  ident_map[L"COMPRESS_ZLIB_LEVEL"] = COMPRESS_ZLIB_LEVEL;
  ident_map[L"FILE_CREATE_NEW"] = FILE_CREATE_NEW;
  ident_map[L"PROCESS_ID"] = PROCESS_ID;
  ident_map[L"PROCESS_ALIVE"] = PROCESS_ALIVE;
  ident_map[L"UNCOMPRESS_DEFLATE_LIMIT"] = UNCOMPRESS_DEFLATE_LIMIT;
  ident_map[L"UNCOMPRESS_GZIP_LIMIT"] = UNCOMPRESS_GZIP_LIMIT;
  ident_map[L"SOCK_TCP_BIND_ADDR"] = SOCK_TCP_BIND_ADDR;
  ident_map[L"SOCK_TCP_SSL_LISTEN_ADDR"] = SOCK_TCP_SSL_LISTEN_ADDR;
  ident_map[L"SOCK_DTLS_LISTEN_ADDR"] = SOCK_DTLS_LISTEN_ADDR;
  ident_map[L"THREAD_CURRENT_ID"] = THREAD_CURRENT_ID;
  ident_map[L"THREAD_IS_ALIVE"] = THREAD_IS_ALIVE;
  ident_map[L"GC_TEST_ADDRESS"] = GC_TEST_ADDRESS;
  ident_map[L"UNCOMPRESS_ZLIB_TRY"] = UNCOMPRESS_ZLIB_TRY;
  ident_map[L"SOCK_TCP_SET_DEADLINE"] = SOCK_TCP_SET_DEADLINE;
  ident_map[L"SOCK_TCP_SHUTDOWN_SEND"] = SOCK_TCP_SHUTDOWN_SEND;
  ident_map[L"STRING_EQUALS"] = STRING_EQUALS;
  ident_map[L"STRING_COMPARE"] = STRING_COMPARE;
  ident_map[L"SERL_INT"] = SERL_INT;
  ident_map[L"SERL_FLOAT"] = SERL_FLOAT;
  ident_map[L"SERL_OBJ_INST"] = SERL_OBJ_INST;
  ident_map[L"SERL_BYTE_ARY"] = SERL_BYTE_ARY;  
  ident_map[L"SERL_CHAR_ARY"] = SERL_CHAR_ARY;
  ident_map[L"SERL_CHAR"] = SERL_CHAR;
  ident_map[L"SERL_INT_ARY"] = SERL_INT_ARY;
  ident_map[L"SERL_OBJ_ARY"] = SERL_OBJ_ARY;  
  ident_map[L"SERL_FLOAT_ARY"] = SERL_FLOAT_ARY;
  ident_map[L"DESERL_INT"] = DESERL_INT;
  ident_map[L"DESERL_FLOAT"] = DESERL_FLOAT;
  ident_map[L"DESERL_OBJ_INST"] = DESERL_OBJ_INST;
  ident_map[L"DESERL_BYTE_ARY"] = DESERL_BYTE_ARY;
  ident_map[L"DESERL_CHAR_ARY"] = DESERL_CHAR_ARY;
  ident_map[L"DESERL_CHAR"] = DESERL_CHAR;
  ident_map[L"DESERL_INT_ARY"] = DESERL_INT_ARY;
  ident_map[L"DESERL_OBJ_ARY"] = DESERL_OBJ_ARY;
  ident_map[L"DESERL_FLOAT_ARY"] = DESERL_FLOAT_ARY;
#endif
}

/****************************
 * Processes language
 * identifies
 ****************************/
void Scanner::CheckIdentifier(int index)
{
  try {
    // copy string
    const size_t length = end_pos - start_pos;
    std::wstring ident(buffer + start_pos, length);

    // The keyword map is authoritative. This used to be a 366-line switch that
    // restated every keyword the map already held -- a token had to be listed
    // in BOTH places or it silently scanned as an identifier -- and it looked
    // the word up with operator[], which INSERTED every non-keyword identifier
    // in the source into the keyword table for the life of the scanner. The
    // switch and the map were verified identical (335 tokens each, including
    // the _SYSTEM-only intrinsics, which the map already gates) before it went.
    const auto found = ident_map.find(ident);
    if(found != ident_map.end()) {
      tokens[index]->SetType(found->second);
    }
    else {
      tokens[index]->SetType(TOKEN_IDENT);
      tokens[index]->SetIdentifier(ident);
    }

    tokens[index]->SetLineNbr(line_nbr);
    tokens[index]->SetLinePos((int)(line_pos - length - 1));
    tokens[index]->SetFileName(filename);
  }
  catch(const std::out_of_range&) {
    Reject(index, L"The identifier could not be read");
    tokens[index]->SetLineNbr(line_nbr);
    tokens[index]->SetLinePos((int)(line_pos - 1));
    tokens[index]->SetFileName(filename);
  }
}

void Scanner::CheckString(int index, bool is_lit, bool is_valid)
{
  // copy string
  const size_t length = end_pos - start_pos;
  std::wstring char_string(buffer + start_pos, length);
  // set string
  if(is_valid) {
    tokens[index]->SetType(TOKEN_CHAR_STRING_LIT);
  }
  else {
    tokens[index]->SetType(TOKEN_BAD_CHAR_STRING_LIT);
  }
  tokens[index]->SetByteLit(is_lit ? 1 : 0);

  tokens[index]->SetIdentifier(char_string);
  tokens[index]->SetLineNbr(line_nbr);
	tokens[index]->SetLinePos((int)(line_pos - length - 2));
  tokens[index]->SetFileName(filename);
}

/****************************
 * Marks a token the scanner
 * cannot read, and says why
 ****************************/
void Scanner::Reject(int index, const std::wstring& msg, int line, int pos)
{
  tokens[index]->SetType(TOKEN_UNKNOWN);
  tokens[index]->SetFileName(filename);
  if(line <= 0) {
    line = tok_line;
    pos = tok_pos;
  }

  // the source line and a caret follow the first line, ahead of any advice; only the
  // first few errors are shown, and finding a line in a large file is not free
  std::wstring text = msg;
  if(text.find(L'^') == std::wstring::npos && ++reject_count <= 64) {
    const std::wstring excerpt = Excerpt(line, pos);
    if(!excerpt.empty()) {
      const size_t newline = text.find(L'\n');
      text = newline == std::wstring::npos ? text + excerpt : text.substr(0, newline) + excerpt + text.substr(newline);
    }
  }

  tokens[index]->SetError(text, line, pos);
}

/****************************
 * The number being scanned,
 * through the current character
 ****************************/
std::wstring Scanner::NumberText()
{
  if(buffer_pos <= start_pos) {
    return L"";
  }

  // through the end of the word the number is part of ('1e3' is named whole, not as '1e')
  size_t end = buffer_pos;
  while(end < buffer_size && (iswalnum(buffer[end]) || buffer[end] == L'_' ||
        (buffer[end] == L'.' && end + 1 < buffer_size && iswdigit(buffer[end + 1])))) {
    end++;
  }

  return std::wstring(buffer + start_pos, end - start_pos);
}

/****************************
 * A character as a message
 * shows it: 'x' (U+0078)
 ****************************/
std::wstring Scanner::DescribeChar(wchar_t c)
{
  if(c == EOB) {
    return L"the end of the file";
  }

  wchar_t hex[16];
  swprintf(hex, 16, L"U+%04X", (unsigned int)c);
  if(c >= 0x20 && c < 0x7f) {
    return std::wstring(L"'") + c + L"' (" + hex + L")";
  }

  return hex;
}

/****************************
 * One source line, no ending
 ****************************/
std::wstring Scanner::GetSourceLine(int line) const
{
  if(!buffer || line < 1) {
    return L"";
  }

  size_t i = 0;
  for(int n = 1; n < line && i < buffer_size; ++i) {
    if(buffer[i] == L'\n') {
      n++;
    }
  }

  size_t end = i;
  while(end < buffer_size && buffer[end] != L'\n' && buffer[end] != L'\r' && buffer[end] != EOB) {
    end++;
  }

  return std::wstring(buffer + i, end - i);
}

/****************************
 * The offset of a 1-based
 * (line, column); the end of
 * the text when it is past it
 ****************************/
static size_t SourceOffset(const wchar_t* buffer, size_t size, int line, int pos)
{
  size_t i = 0;
  for(int n = 1; n < line && i < size; ++i) {
    if(buffer[i] == L'\n') {
      n++;
    }
  }
  for(int column = 1; column < pos && i < size && buffer[i] != L'\n'; ++column) {
    ++i;
  }

  return i;
}

/****************************
 * The source before a place
 ****************************/
std::wstring Scanner::GetSourceBefore(int line, int pos) const
{
  if(!buffer || line < 1) {
    return L"";
  }

  size_t end = SourceOffset(buffer, buffer_size, line, pos);
  for(size_t i = 0; i < end; ++i) {
    if(buffer[i] == EOB) {
      end = i;
    }
  }

  return std::wstring(buffer, end);
}

/****************************
 * Starts at a place of the
 * text; call before the first
 * token is read
 ****************************/
void Scanner::StartAt(int line, int pos)
{
  if(!buffer || !is_first_token || line < 1 || pos < 1) {
    return;
  }

  buffer_pos = SourceOffset(buffer, buffer_size, line, pos);
  line_nbr = line;
  line_pos = pos;
}

/****************************
 * Says where the text stands in
 * the source it was cut from;
 * call before the first token
 * is read
 ****************************/
void Scanner::PlaceAt(int line, int pos)
{
  if(!buffer || !is_first_token || line < 1 || pos < 1) {
    return;
  }

  line_nbr = line;
  line_pos = pos;
}

/****************************
 * The source line and a caret
 * under the column, indented
 * as a detail of a message
 ****************************/
std::wstring Scanner::Excerpt(int line, int pos) const
{
  std::wstring text = GetSourceLine(line);
  if(text.empty()) {
    return L"";
  }

  // a long line is cut to a window around the column
  size_t shift = 0;
  std::wstring head;
  std::wstring tail;
  if(text.size() > 110) {
    if(pos > 60) {
      shift = pos - 60;
      head = L"...";
    }
    if(shift + 110 < text.size()) {
      tail = L"...";
    }
    text = text.substr(shift, 110);
  }

  // The console may not be able to print a non-ASCII character, and a stream that
  // fails on one drops everything after it: show '?' in its place (one column each,
  // so the caret still lines up).
  for(size_t i = 0; i < text.size(); ++i) {
    if(text[i] > 0x7e || (text[i] < 0x20 && text[i] != L'	')) {
      text[i] = L'?';
    }
  }

  // the caret keeps tabs, so it lines up whatever the tab width
  std::wstring pad;
  for(int i = 0; i < pos - 1 - (int)shift && i < (int)text.size(); ++i) {
    pad += text[i] == L'\t' ? L'\t' : L' ';
  }
  for(int i = (int)text.size(); i < pos - 1 - (int)shift; ++i) {
    pad += L' ';
  }

  return L"\n\t    " + head + text + tail + L"\n\t    " + std::wstring(head.size(), L' ') + pad + L"^";
}

/****************************
 * The '{' left open at the end
 * of the file. Skips comments,
 * strings and characters the
 * way the scanner does. A '}'
 * closes the nearest open '{' at
 * its own indentation; any open
 * '{' above that one lost its
 * brace, and is the likely
 * culprit.
 ****************************/
std::vector<Scanner::OpenBrace> Scanner::FindUnclosedBraces() const
{
  struct Open {
    int line;
    int pos;
    int indent;
  };

  std::vector<OpenBrace> result;
  if(!buffer) {
    return result;
  }

  std::vector<Open> stack;
  std::vector<Open> lost;
  int line = 1;
  int col = 1;
  int cur_indent = 0;
  int line_indent = 0;
  bool seen_text = false;
  size_t i = 0;
  const size_t n = buffer_size;

  // a new line starts: the indentation is measured again
  #define NEW_LINE { line++; col = 1; cur_indent = 0; seen_text = false; }

  while(i < n && buffer[i] != EOB) {
    const wchar_t c = buffer[i];
    const wchar_t d = i + 1 < n ? buffer[i + 1] : EOB;

    // indentation of the line this character is on: what sits before its first
    // non-blank character, a tab counting as four
    bool first_on_line = false;
    if(!seen_text) {
      if(c == L' ') {
        cur_indent++;
      }
      else if(c == L'\t') {
        cur_indent += 4;
      }
      else if(c != L'\n' && c != L'\r') {
        seen_text = true;
        first_on_line = true;
        line_indent = cur_indent;
      }
    }

    // block comments: #~ ... ~#  and  /* ... */
    if((c == L'#' && d == L'~') || (c == L'/' && d == L'*')) {
      const wchar_t close_a = c == L'#' ? L'~' : L'*';
      const wchar_t close_b = c == L'#' ? L'#' : L'/';
      i += 2; col += 2;
      while(i < n && buffer[i] != EOB && !(buffer[i] == close_a && i + 1 < n && buffer[i + 1] == close_b)) {
        if(buffer[i] == L'\n') { NEW_LINE } else { col++; }
        i++;
      }
      i += 2; col += 2;
      continue;
    }
    // line comments: # and //
    if(c == L'#' || (c == L'/' && d == L'/')) {
      while(i < n && buffer[i] != L'\n' && buffer[i] != EOB) { i++; col++; }
      continue;
    }
    // strings, which may span lines; a backslash skips the next character
    if(c == L'"') {
      i++; col++;
      while(i < n && buffer[i] != EOB && buffer[i] != L'"') {
        if(buffer[i] == L'\\' && i + 1 < n) {
          i++; col++;
        }
        if(buffer[i] == L'\n') { NEW_LINE } else { col++; }
        i++;
      }
      i++; col++;
      continue;
    }
    // character literals stay on one line
    if(c == L'\'') {
      i++; col++;
      if(i < n && buffer[i] == L'\\') { i++; col++; }
      for(int k = 0; k < 8 && i < n && buffer[i] != EOB && buffer[i] != L'\'' && buffer[i] != L'\n'; ++k) { i++; col++; }
      if(i < n && buffer[i] == L'\'') { i++; col++; }
      continue;
    }

    if(c == L'{') {
      Open open;
      open.line = line;
      open.pos = col;
      open.indent = line_indent;
      stack.push_back(open);
    }
    else if(c == L'}' && !stack.empty()) {
      // a '}' that starts its line closes the block opened at the same indentation;
      // the blocks opened after it never closed
      size_t match = stack.size() - 1;
      if(first_on_line) {
        for(size_t k = stack.size(); k > 0; --k) {
          if(stack[k - 1].indent == line_indent) {
            match = k - 1;
            break;
          }
        }
      }

      for(size_t k = match + 1; k < stack.size(); ++k) {
        lost.push_back(stack[k]);
      }
      stack.resize(match);
    }

    if(c == L'\n') { NEW_LINE } else { col++; }
    i++;
  }
  #undef NEW_LINE

  // the likeliest culprit first: the earliest block that lost its brace to an
  // indentation mismatch, else the innermost block still open at the end
  for(size_t k = 0; k < lost.size(); ++k) {
    OpenBrace brace;
    brace.line = lost[k].line;
    brace.pos = lost[k].pos;
    result.push_back(brace);
  }
  for(size_t k = stack.size(); k > 0; --k) {
    OpenBrace brace;
    brace.line = stack[k - 1].line;
    brace.pos = stack[k - 1].pos;
    result.push_back(brace);
  }

  return result;
}

/****************************
 * Where a string opened on a
 * line and never closed there
 ****************************/
bool Scanner::FindUnpairedQuote(int before_line, int& line_out, int& pos_out) const
{
  if(!buffer) {
    return false;
  }

  int line = 1;
  size_t i = 0;
  const size_t n = buffer_size;
  while(i < n && line < before_line) {
    bool in_string = false;
    int string_col = 0;
    size_t j = i;
    for(; j < n && buffer[j] != L'\n' && buffer[j] != EOB; ++j) {
      const wchar_t c = buffer[j];
      if(in_string) {
        if(c == L'\\') {
          j++;
        }
        else if(c == L'"') {
          in_string = false;
        }
      }
      else if(c == L'#') {
        break;
      }
      else if(c == L'\'') {
        // a character literal such as '"' is skipped whole
        size_t k = j + 1;
        if(k < n && buffer[k] == L'\\') {
          k++;
        }
        k++;
        if(k < n && buffer[k] == L'\'') {
          j = k;
        }
      }
      else if(c == L'"') {
        in_string = true;
        string_col = (int)(j - i) + 1;
      }
    }

    if(in_string) {
      line_out = line;
      pos_out = string_col;
      return true;
    }

    while(j < n && buffer[j] != L'\n' && buffer[j] != EOB) {
      j++;
    }
    i = j + 1;
    line++;
  }

  return false;
}

void Scanner::ParseInteger(int index, int base /*= 0*/)
{
  // copy string
  const size_t length = end_pos - start_pos;
  std::wstring ident(buffer + start_pos, length);
  const std::wstring written = ident;

  // A 'u' suffix reads the literal across the whole unsigned range and keeps
  // its bit pattern. The value's type is unchanged -- the suffix affects how
  // the number is scanned, not what it is.
  bool is_unsigned = false;
  if(ident.back() == L'u' || ident.back() == L'U') {
    is_unsigned = true;
    ident.pop_back();
  }

  // the digits after a '0b' or '0o' prefix; a bare prefix has none
  const bool is_prefixed = base == 2 || base == 8;

  if(ident.back() == L'_') {
    Reject(index, L"Number ends with a digit separator: '" + written +
                  L"'\n\tA '_' must sit between two digits, as in 1_000_000");
  }
  else if(is_prefixed && ident.size() < 3) {
    Reject(index, std::wstring(base == 2 ? L"Binary" : L"Octal") + L" literal has no digits: '" + written +
                  L"'\n\tWrite digits after the prefix, as in " + (base == 2 ? L"0b1010 (digits 0 and 1)" : L"0o17 (digits 0 to 7)"));
  }
  // A decimal literal with a leading zero ('010', '09'). It was read as
  // octal, so '010' compiled silently as 8 and '09' was an unknown token. It
  // is an error, as in Python 3: octal is written '0o10'. '0' alone, and
  // floats such as '0.5', are unaffected.
  else if(base == 10 && ident.size() > 1 && ident[0] == L'0' &&
          std::all_of(ident.begin(), ident.end(), [](wchar_t c) { return iswdigit(c) || c == L'_'; })) {
    ident.erase(std::remove(ident.begin(), ident.end(), L'_'), ident.end());
    tokens[index]->SetType(TOKEN_LEADING_ZERO_INT_LIT);
    tokens[index]->SetIdentifier(ident);
    tokens[index]->SetInt64Lit(0);
  }
  else {
    ident.erase(std::remove(ident.begin(), ident.end(), L'_'), ident.end());

    // parse and check for errors
    wchar_t* ending = nullptr;
    errno = 0;

    // Hex, octal and binary are bit-pattern notation, so they are read as
    // unsigned: 0xFFFFFFFFFFFFFFFF is every bit set, not a saturated maximum.
    if(is_unsigned || base == 16 || is_prefixed) {
      const unsigned long long value = is_prefixed
        ? wcstoull(ident.c_str() + 2, &ending, base)
        : wcstoull(ident.c_str(), &ending, base);
      tokens[index]->SetInt64Lit((INT64_VALUE)value);
    }
    else {
      tokens[index]->SetInt64Lit(wcstoll(ident.c_str(), &ending, base));
    }

    // set token. A literal too large for its range used to saturate silently,
    // so 99999999999999999999 compiled as the signed maximum.
    if(errno == ERANGE && !*ending) {
      // well formed, but too large: say so rather than "unexpected token"
      tokens[index]->SetType(TOKEN_BAD_INT_LIT);
      tokens[index]->SetIdentifier(ident);
      // 9223372036854775808 (2^63) is out of range as written, but negated it
      // is Int's minimum. The value marks it, so the parser can accept
      // '-9223372036854775808' and still reject the bare literal, as Java
      // does. Every other out-of-range literal carries 0.
      INT64_VALUE magnitude_marker = 0;
      if(!is_unsigned && base != 16 && !is_prefixed) {
        errno = 0;
        wchar_t* unsigned_ending = nullptr;
        const unsigned long long magnitude = wcstoull(ident.c_str(), &unsigned_ending, base);
        if(errno != ERANGE && !*unsigned_ending && magnitude == 0x8000000000000000ULL) {
          magnitude_marker = INT64_MIN;
        }
      }
      tokens[index]->SetInt64Lit(magnitude_marker);
    }
    else if(base == 16 && written.size() <= 2) {
      Reject(index, L"Hexadecimal literal has no digits: '" + written + L"' is followed by " + DescribeChar(cur_char) +
                    L"\n\tWrite hex digits after the prefix, as in 0x1F");
    }
    else if(errno == ERANGE || *ending) {
      const wchar_t bad = *ending ? *ending : L'?';
      const wchar_t* kind = base == 2 ? L"binary" : base == 8 ? L"octal" : base == 16 ? L"hexadecimal" : L"decimal";
      std::wstring hint;
      if(base == 2) {
        hint = L"A binary literal has only the digits 0 and 1 after '0b'.";
      }
      else if(base == 8) {
        hint = (bad == L'8' || bad == L'9') ? L"'8' and '9' are not octal digits; an octal literal uses 0 to 7 after '0o'." :
                                              L"An octal literal has only the digits 0 to 7 after '0o'.";
      }
      else if(base == 16) {
        hint = L"A hexadecimal literal has only 0-9 and A-F after '0x'.";
      }
      else {
        hint = L"A decimal literal has only the digits 0-9 (with '_' separators and an optional 'u' suffix). "
               L"Hex starts with '0x', binary with '0b', octal with '0o'. A name cannot start with a digit.";
      }
      Reject(index, L"Invalid digit " + DescribeChar(bad) + L" in " + kind + L" literal '" + written + L"'\n\t" + hint);
    }
    else {
      tokens[index]->SetType(TOKEN_INT_LIT);
    }
  }

  tokens[index]->SetLineNbr(line_nbr);
  tokens[index]->SetLinePos((int)(line_pos - length - 1));
  tokens[index]->SetFileName(filename);
}

// True when a float literal's digits before its exponent are not all zero,
// so a zero result means the value underflowed rather than was written as 0.
bool Scanner::HasNonZeroMantissa(const std::wstring& ident)
{
  for(const wchar_t c : ident) {
    if(c == L'e' || c == L'E') {
      return false;
    }
    if(c >= L'1' && c <= L'9') {
      return true;
    }
  }
  return false;
}

void Scanner::ParseDouble(int index)
{
  // copy string
  const size_t length = end_pos - start_pos;
  std::wstring ident(buffer + start_pos, length);
  const std::wstring written = ident;

  if(ident.back() == L'_') {
    Reject(index, L"Number ends with a digit separator: '" + written +
                  L"'\n\tA '_' must sit between two digits, as in 1_000.5");
  }
  else {
    ident.erase(std::remove(ident.begin(), ident.end(), L'_'), ident.end());

    // parse and check for errors
    wchar_t* ending;
    const double value = wcstod(ident.c_str(), &ending);
    tokens[index]->SetFloatLit(value);
    if(wcslen(ending)) {
      if((ending[0] == L'e' || ending[0] == L'E' || ending[0] == L'+' || ending[0] == L'-') &&
         (ending[1] == L'\0' || ((ending[1] == L'+' || ending[1] == L'-') && ending[2] == L'\0'))) {
        Reject(index, L"Float literal ends in an exponent with no digits: '" + written +
                      L"'\n\tWrite digits after the 'e', as in 1.5e3 or 1.5e-3");
      }
      else {
        Reject(index, L"Invalid character " + DescribeChar(ending[0]) + L" in float literal '" + written +
                      L"'\n\tA float is digits with one '.', optionally followed by an exponent such as e3, e-3 or e+3");
      }
    }
    // A literal past the double range used to compile silently as infinity
    // (1.0e999), and one below it as zero (1.0e-999). The range is judged by
    // the value, not by errno: glibc and BSD set ERANGE for a subnormal
    // result while MSVC does not, and a subnormal (1.0e-310) is a valid,
    // exactly rounded double that must still compile.
    else if(std::isinf(value) || (value == 0.0 && HasNonZeroMantissa(ident))) {
      tokens[index]->SetType(TOKEN_BAD_FLOAT_LIT);
      tokens[index]->SetIdentifier(ident);
    }
    else {
      tokens[index]->SetType(TOKEN_FLOAT_LIT);
    }
  }

  tokens[index]->SetLineNbr(line_nbr);
  tokens[index]->SetLinePos((int)(line_pos - length - 1));
  tokens[index]->SetFileName(filename);
}

void Scanner::ParseUnicodeChar(int index)
{
  // copy string
  const size_t length = end_pos - start_pos;
  if(length < 5) {
    std::wstring ident(buffer + start_pos, length);
    // set token
    tokens[index]->SetType(TOKEN_CHAR_LIT);
    tokens[index]->SetCharLit((wchar_t)wcstol(ident.c_str(), nullptr, 16));
    tokens[index]->SetLineNbr(line_nbr);
    tokens[index]->SetLinePos((int)(line_pos - length - 1));
    tokens[index]->SetFileName(filename);
  }
  else {
    Reject(index, L"Unicode escape has " + std::to_wstring(length) + L" hex digits: '\\u" +
                  std::wstring(buffer + start_pos, length) + L"'\n\tA \\u escape takes at most 4 hex digits, as in '\\u00e9'");
    tokens[index]->SetLineNbr(line_nbr);
    tokens[index]->SetLinePos((int)(line_pos - length - 1));
    tokens[index]->SetFileName(filename);
  }
}

/****************************
 * Reads a source input file
 ****************************/
void Scanner::ReadFile()
{
  buffer_pos = 0;
  is_first_token = true;
  buffer = LoadFileBuffer(filename, buffer_size);
  nul_replaced = false;
  for(size_t i = 0; buffer && i < buffer_size; ++i) {
    if(buffer[i] == EOB) {
      buffer[i] = 0x2400;
      nul_replaced = true;
    }
  }

#ifdef _DEBUG
  GetLogger() << L"---------- Source: '" << filename << L"' ---------" << std::endl;
#endif
}

/****************************
 * Processes the next token
 ****************************/
void Scanner::NextToken()
{
  if(!buffer) {
    for(int i = 0; i < LOOK_AHEAD; ++i) {
      tokens[i]->SetType(TOKEN_END_OF_STREAM);
      tokens[i]->SetFileName(filename);
      tokens[i]->SetLineNbr(0);
      tokens[i]->SetLinePos(0);
    };
  }
  else if(is_first_token) {
    NextChar();
    for(int i = 0; i < LOOK_AHEAD; ++i) {
      ParseToken(i);
    }
    is_first_token = false;
  } 
  else {
    int i = 1;
    for(; i < LOOK_AHEAD; ++i) {
      tokens[i - 1]->Copy(tokens[i]);
    }
    ParseToken(i - 1);
  }
}

/****************************
 * Gets the current token
 ****************************/
Token* Scanner::GetToken(int index)
{
  if(index < LOOK_AHEAD) {
    return tokens[index];
  }

  return nullptr;
}

/****************************
 * Saves and restores the
 * state ParseToken() changes
 * so tokens can be peeked
 * past the lookahead buffer
 ****************************/
void Scanner::SavePeekState(PeekState& state)
{
  state.buffer_pos = buffer_pos;
  state.start_pos = start_pos;
  state.end_pos = end_pos;
  state.cur_char = cur_char;
  state.nxt_char = nxt_char;
  state.nxt_nxt_char = nxt_nxt_char;
  state.line_nbr = line_nbr;
  state.line_pos = line_pos;
  state.token.Copy(tokens[LOOK_AHEAD - 1]);
}

void Scanner::RestorePeekState(PeekState& state)
{
  buffer_pos = state.buffer_pos;
  start_pos = state.start_pos;
  end_pos = state.end_pos;
  cur_char = state.cur_char;
  nxt_char = state.nxt_char;
  nxt_nxt_char = state.nxt_nxt_char;
  line_nbr = state.line_nbr;
  line_pos = state.line_pos;
  tokens[LOOK_AHEAD - 1]->Copy(&state.token);
}

/****************************
 * Gets a token type at any
 * lookahead distance. Past the
 * fixed buffer, tokens are
 * scanned into the last slot
 * and the scanner is restored.
 ****************************/
ScannerTokenType Scanner::PeekType(int index)
{
  const int last = LOOK_AHEAD - 1;
  if(index < 0) {
    return TOKEN_END_OF_STREAM;
  }
  if(index <= last) {
    return tokens[index]->GetType();
  }
  if(!buffer || is_first_token) {
    return TOKEN_END_OF_STREAM;
  }

  PeekState state;
  SavePeekState(state);

  ScannerTokenType type = tokens[last]->GetType();
  for(int i = last; i < index && type != TOKEN_END_OF_STREAM; ++i) {
    ParseToken(last);
    type = tokens[last]->GetType();
  }

  RestorePeekState(state);
  return type;
}

/****************************
 * With tokens[index - 1] an
 * open parenthesis, gets the
 * type of the token after its
 * matching close, scanning
 * past the buffer in one pass
 ****************************/
ScannerTokenType Scanner::PeekAfterParens(int index)
{
  const int last = LOOK_AHEAD - 1;
  if(index < 1 || index > LOOK_AHEAD) {
    return TOKEN_END_OF_STREAM;
  }

  int paren_depth = 1;
  // tokens already buffered
  for(int i = index; i <= last; ++i) {
    const ScannerTokenType type = tokens[i]->GetType();
    if(paren_depth == 0 || type == TOKEN_END_OF_STREAM) {
      return type;
    }
    if(type == TOKEN_OPEN_PAREN) {
      paren_depth++;
    }
    else if(type == TOKEN_CLOSED_PAREN) {
      paren_depth--;
    }
  }

  if(!buffer || is_first_token) {
    return TOKEN_END_OF_STREAM;
  }

  // tokens past the buffer, scanned into the last slot
  PeekState state;
  SavePeekState(state);

  ScannerTokenType type;
  do {
    ParseToken(last);
    type = tokens[last]->GetType();
    if(paren_depth == 0) {
      break;
    }
    if(type == TOKEN_OPEN_PAREN) {
      paren_depth++;
    }
    else if(type == TOKEN_CLOSED_PAREN) {
      paren_depth--;
    }
  }
  while(type != TOKEN_END_OF_STREAM && type != TOKEN_NO_INPUT);

  RestorePeekState(state);
  return type;
}

/****************************
 * From tokens[index] on, tells
 * whether a '{' is met before
 * the statement the tokens are
 * in ends: before a ';' or ','
 * and before a ')', ']' or '}'
 * that closes something opened
 * earlier. What a '(' or '['
 * opened on the way holds is
 * skipped whole, braces and
 * ';' included (a lambda's
 * block in a call's arguments).
 *
 * The ';' between statements is
 * optional, so the statement can
 * also end with no token of its
 * own: where a value is followed
 * by a name, a literal or a
 * reserved word with no operator
 * between them, the second one
 * starts the next statement. In
 *   copy := match - 1
 *   if(copy = 4) { .. }
 * the '{' is the block of the
 * 'if'. It was taken for the
 * arms of a 'match -1 if(..) {',
 * and the subtraction of a
 * variable named 'match' was
 * refused with "Expected '{'".
 * An assignment (':=', '+=', ..)
 * ends the look too: what was
 * read is the target of the
 * next statement. And the '{'
 * counts only after a value: the
 * block of 'name ?? { .. }'
 * follows an operator.
 *
 * 'prompt' and a string that
 * opens on its line are one
 * value, a prompt literal
 * (Parser::IsPromptLiteral), not
 * two: 'match -1 + prompt "x"
 * ->ToString()->Size() {' is a
 * match.
 ****************************/
/****************************
 * Whether a string literal's
 * token opens on 'line'. The
 * token of a string that runs
 * over several lines is placed
 * on its last one.
 ****************************/
bool Scanner::StringOpensOnLine(Token* token, int line)
{
  int open_line = token->GetLineNumber();
  if(token->GetIdentifier().find(L'\n') != std::wstring::npos) {
    const MultiLineString* multi = FindMultiLineStringEndingOn(open_line);
    if(multi) {
      open_line = multi->line;
    }
  }

  return open_line == line;
}

bool Scanner::PeekBlockAhead(int index)
{
  const int last = LOOK_AHEAD - 1;
  if(index < 0 || index > last) {
    return false;
  }

  // 0 at the level of tokens[index]; a '{' counts only inside a '(' or '['
  int nesting = 0;
  bool found = false;
  // whether the token before, at the level of tokens[index], ended a value: a name, a
  // literal, a reserved word ('true', 'Nil'), a ')' or a ']'
  bool after_value = false;
  // Takes one token; true when it settles the answer, which is then in 'found'.
  // The loops below end on what this returns. It used to set a flag it captured by
  // reference, and the loop over the tokens past the buffer tested that flag: a reader
  // (and Coverity, CID 1689716) sees nothing in that loop's body assign it, takes the loop
  // for endless and the RestorePeekState after it for dead code. It was reached, on every
  // call that scanned past the buffer; written this way that is plain.
  // the line of the word 'prompt' when it was the token before, at that level; 0 otherwise
  int prompt_line = 0;
  // the same for the word 'match': a name, a literal or '(' on its line is the subject of
  // a match inside this one ('match match two { .. } { .. }'), not the next statement
  int match_line = 0;
  auto settles = [this, &nesting, &found, &after_value, &prompt_line, &match_line](Token* token) -> bool {
    const ScannerTokenType type = token->GetType();
    if(nesting == 0) {
      const int word_line = prompt_line;
      const int inner_line = match_line;
      prompt_line = 0;
      match_line = 0;
      // names, literals and reserved words: every type from TOKEN_IDENT on
      if(type >= TOKEN_IDENT) {
        if(after_value) {
          // the string of a prompt literal: still the value its word began
          if(word_line > 0 && (type == TOKEN_CHAR_STRING_LIT || type == TOKEN_BAD_CHAR_STRING_LIT) &&
             StringOpensOnLine(token, word_line)) {
            return false;
          }
          // two values in a row: the second is the next statement's first token,
          // unless it is the subject of a match written inside this one. That
          // subject is a value like the first: the word 'prompt' or 'match' is
          // noted below, so that its string or its own subject is part of it
          // ('match match prompt "x"->Size() { .. } { .. }').
          if(inner_line == 0 || token->GetLineNumber() != inner_line) {
            return true;
          }
        }
        after_value = true;
        if(type == TOKEN_IDENT && token->GetIdentifier() == L"prompt") {
          prompt_line = token->GetLineNumber();
        }
        else if(type == TOKEN_IDENT && token->GetIdentifier() == L"match") {
          match_line = token->GetLineNumber();
        }
        return false;
      }

      // the '{' of the arms follows the subject, a value
      if(type == TOKEN_OPEN_BRACE) {
        found = after_value;
        return true;
      }

      // 'i++' and 'i--' are still the value; any other token is taken first, and unless
      // it is a ')' or ']' that ends a group (below) a value is expected after it
      if(type != TOKEN_ADD_ADD && type != TOKEN_SUB_SUB) {
        after_value = false;
      }
    }

    switch(type) {
    case TOKEN_OPEN_BRACE:
      ++nesting;
      return false;

    case TOKEN_ASSIGN:
    case TOKEN_ADD_ASSIGN:
    case TOKEN_SUB_ASSIGN:
    case TOKEN_MUL_ASSIGN:
    case TOKEN_DIV_ASSIGN:
      return nesting == 0;

    case TOKEN_OPEN_PAREN:
    case TOKEN_OPEN_BRACKET:
      ++nesting;
      return false;

    case TOKEN_CLOSED_PAREN:
    case TOKEN_CLOSED_BRACKET:
    case TOKEN_CLOSED_BRACE:
      if(nesting == 0) {
        return true;
      }
      --nesting;
      after_value = nesting == 0;
      return false;

    case TOKEN_SEMI_COLON:
    case TOKEN_COMMA:
      return nesting == 0;

    case TOKEN_END_OF_STREAM:
    case TOKEN_NO_INPUT:
      return true;

    default:
      return false;
    }
  };

  // tokens already buffered
  for(int i = index; i <= last; ++i) {
    if(settles(tokens[i])) {
      return found;
    }
  }
  if(!buffer || is_first_token) {
    return found;
  }

  // tokens past the buffer, scanned into the last slot; the end of the text settles it
  // if nothing does before, so the scanner is always put back where it was
  PeekState state;
  SavePeekState(state);
  bool settled = false;
  while(!settled) {
    ParseToken(last);
    settled = settles(tokens[last]);
  }
  RestorePeekState(state);

  return found;
}

/****************************
 * Gets the next character.
 * Note, EOB is returned at
 * end of a stream
 ****************************/
void Scanner::NextChar()
{
  if(buffer_pos < buffer_size) {
    // line number
    if(cur_char == L'\n') {
      line_nbr++;
      line_pos = 1;
    }
    // current character    
    line_pos++;
    cur_char = buffer[buffer_pos++];
    // next character
    if(buffer_pos < buffer_size) {
      nxt_char = buffer[buffer_pos];
      // next next character
      if(buffer_pos + 1 < buffer_size) {
        nxt_nxt_char = buffer[buffer_pos + 1];
      }
      // end of file
      else {
        nxt_nxt_char = EOB;
      }
    }
    // end of file
    else {
      nxt_char = EOB;
    }
  }
  // end of file
  else {
    cur_char = EOB;
  }
}

/****************************
 * Processes white space
 ****************************/
void Scanner::Whitespace()
{
  while(WHITE_SPACE && cur_char != EOB) {
    NextChar();
  }
}

/****************************
 * Processes comments
 ****************************/
void Scanner::Comments()
{
  // only the last comment before a token can be its tool doc comment
  pending_doc = -1;

  while((cur_char == COMMENT || (cur_char == ALT_COMMENT && (nxt_char == ALT_COMMENT || nxt_char == ALT_EXTENDED_COMMENT))) && cur_char != EOB) {
    const bool is_hash = cur_char == COMMENT;
    const int comment_line = line_nbr;
    const int comment_pos = (int)line_pos - 1;
    pending_doc = -1;
    NextChar();

    // extended comment
    if(cur_char == EXTENDED_COMMENT || (cur_char == ALT_EXTENDED_COMMENT)) {
      NextChar();
      const size_t body_start = buffer_pos - 1;
      while(!((cur_char == EXTENDED_COMMENT && nxt_char == COMMENT) || (cur_char == ALT_EXTENDED_COMMENT && nxt_char == ALT_COMMENT)) && cur_char != EOB) {
        NextChar();
      }
      // a '#~ ... ~#' comment that was closed may be a tool doc comment (see ToolDoc); one that runs to the end of the file is not
      if(is_hash && cur_char != EOB) {
        NoteToolDoc(body_start, buffer_pos - 1, comment_line, comment_pos);
      }
      NextChar();
      NextChar();
    }
    // line comment
    else {
      while(cur_char != L'\n' && cur_char != EOB) {
        NextChar();
      }
    }
    Whitespace();
  }
}

/****************************
 * Records a '#~ ... ~#' comment, given by the buffer range of its text, if one of its lines starts with
 * '@tool' (after blanks) and the word ends there. '@tools' or '@tool_name' do not count, nor does a
 * mention in the middle of a line. A comment seen again after a lookahead is not recorded twice.
 ****************************/
void Scanner::NoteToolDoc(size_t start, size_t end, int line, int pos)
{
  if(end <= start || end > buffer_size) {
    return;
  }

  // characters by code (10 line feed, 13 carriage return, 9 tab, 32 space)
  bool found = false;
  bool line_start = true;
  for(size_t i = start; i < end && !found; ++i) {
    const wchar_t c = buffer[i];
    if(c == 10) {
      line_start = true;
    }
    else if(c == 32 || c == 9 || c == 13) {
      // blanks keep a line start
    }
    else {
      if(line_start && c == L'@') {
        // '@tool', '@resource' or '@prompt', and the word ends there
        static const wchar_t* const words[] = { L"tool", L"resource", L"prompt" };
        for(size_t w = 0; w < 3 && !found; ++w) {
          const size_t len = wcslen(words[w]);
          if(i + 1 + len <= end && wcsncmp(buffer + i + 1, words[w], len) == 0) {
            const size_t after = i + 1 + len;
            if(after == end || buffer[after] == 32 || buffer[after] == 9 || buffer[after] == 13 || buffer[after] == 10) {
              found = true;
            }
          }
        }
      }
      line_start = false;
    }
  }

  if(!found) {
    return;
  }

  // the same comment, met again after a peek
  for(size_t i = tool_docs.size(); i > 0; --i) {
    if(tool_docs[i - 1].offset == start) {
      pending_doc = (int)(i - 1);
      return;
    }
  }

  ToolDoc doc;
  doc.offset = start;
  doc.text.assign(buffer + start, end - start);
  doc.line = line;
  doc.pos = pos;
  tool_docs.push_back(std::move(doc));
  pending_doc = (int)tool_docs.size() - 1;
}

/****************************
 * Parses a token
 ****************************/
void Scanner::ParseToken(int index)
{
  // unable to load buffer
  if(!buffer) {
    tokens[index]->SetType(TOKEN_NO_INPUT);
    return;
  }
  
  // ignore white space
  Whitespace();

  // ignore comments
  Comments();
  tokens[index]->SetDocId(pending_doc);

  // where this token starts, for the errors that belong at its first character
  tok_line = line_nbr;
  tok_pos = (int)line_pos - 1;

  // Every token starts with that position. The paths below that know better set
  // their own, but a character literal never set one: its Token kept the line of
  // whatever that look-ahead slot held before, and in a Scanner made for the text
  // of an interpolation ("{$'z'}") the slot was new and the line was whatever the
  // allocator left there. That number goes into the debug image, so 'obc -debug'
  // wrote a different file on every run.
  tokens[index]->SetLineNbr(tok_line);
  tokens[index]->SetLinePos(tok_pos);

  // character string
  if(cur_char == L'\"' || (cur_char == L'$' && nxt_char == L'\"')) {
    bool is_lit = false;
    if(cur_char == L'$') {
      is_lit = true;
      NextChar();
    }
    NextChar();

    // mark
    start_pos = buffer_pos - 1;
    // where the text starts, for what is located inside it (Token::SetTextStart)
    const int text_line = line_nbr;
    const int text_pos = (int)line_pos - 1;
    bool is_valid = true;
    wchar_t bad_escape = 0;
    int bad_line = 0;
    int bad_pos = 0;
    while(cur_char != L'\"' && cur_char != EOB) {
      if(cur_char == L'\\') {
        NextChar();
        if(!is_lit && !std::isdigit(cur_char)) {
          switch(cur_char) {
          case L'"':
          case L'\\':
          case L'u':
          case L'x':
          case L'X':
          case L'n':
          case L'r':
          case L'b':
          case L'a':
          case L'e':
          case L'f':
          case L't':
          case L'$':
          case L'0':
          case L'1':
          case L'2':
          case L'3':
          case L'4':
          case L'5':
          case L'6':
          case L'7':
          case L'8':
          case L'9':
            break;

          default:
            if(is_valid) {
              bad_escape = cur_char;
              bad_line = line_nbr;
              bad_pos = (int)line_pos - 2;
            }
            is_valid = false;
            break;
          }
        }
      }

      NextChar();
    }
    // mark
    end_pos = buffer_pos - 1;
    const bool unterminated = cur_char == EOB;
    const int last_line = line_nbr;
    // check string
    NextChar();
    CheckString(index, is_lit, is_valid && !unterminated);
    tokens[index]->SetTextStart(text_line, text_pos);

    if(!unterminated && last_line > tok_line) {
      MultiLineString multi;
      multi.line = tok_line;
      multi.pos = tok_pos;
      multi.end_line = last_line;
      multiline_strings.push_back(multi);
    }

    // The reasons are given at the character that is wrong, not where the
    // token ended: an unterminated string ends at the end of the file.
    if(unterminated) {
      // a string that ran across lines swallows the next quote, so the quote the
      // error lands on is often the one after the mistake: say where an earlier
      // string was left open
      std::wstring earlier;
      int open_line = 0;
      int open_pos = 0;
      if(FindUnpairedQuote(tok_line, open_line, open_pos)) {
        earlier = L"\n\tThe real mistake may be earlier: the string opened at line " + std::to_wstring(open_line) + L", column " +
                  std::to_wstring(open_pos) + L" is not closed on its line, so it ran on to the next quote:" + Excerpt(open_line, open_pos);
      }

      const int lines = last_line - tok_line;
      tokens[index]->SetError(L"Unterminated string literal: the closing '\"' is missing\n\tThe string opened at line " +
                              std::to_wstring(tok_line) + L", column " + std::to_wstring(tok_pos) +
                              (lines > 0 ? L" and ran " + std::to_wstring(lines) + (lines == 1 ? L" line" : L" lines") + L" to the end of the file"
                                         : L" and ran to the end of the file") +
                              L", so the rest of the file was read as text." + Excerpt(tok_line, tok_pos) +
                              L"\n\tAdd the closing '\"' (or escape a quote inside the string as \\\")" + earlier, tok_line, tok_pos);
    }
    else if(!is_valid) {
      tokens[index]->SetError(L"Invalid escape sequence '\\" + std::wstring(1, bad_escape) + L"' in a string literal" +
                              Excerpt(bad_line, bad_pos) +
                              L"\n\tValid escapes: \\\\ \\\" \\n \\r \\t \\b \\a \\e \\f \\$ \\0 \\uXXXX \\xXX and \\ followed by a digit."
                              L" To write a literal backslash, double it: \\\\", bad_line, bad_pos);
    }
    return;
  }
  // character
  else if(cur_char == L'\'') {
    NextChar();
    // escape or hex/unicode encoding
    if(cur_char == L'\\') {
      NextChar();
      // read unicode string
      if(cur_char == L'u' || cur_char == L'x' || cur_char == L'X') {
        NextChar();
        start_pos = buffer_pos - 1;
        while(iswdigit(cur_char) || (cur_char >= L'a' && cur_char <= L'f') || (cur_char >= L'A' && cur_char <= L'F')) {
          NextChar();
        }
        end_pos = buffer_pos - 1;
        ParseUnicodeChar(index);
        if(cur_char != L'\'' && tokens[index]->GetType() != TOKEN_UNKNOWN) {
          Reject(index, L"Character literal is not closed: expected ' after the unicode escape but found " + DescribeChar(cur_char) +
                        Excerpt(tok_line, tok_pos), tok_line, tok_pos);
        }
        else if(cur_char != L'\'') {
          tokens[index]->SetError(tokens[index]->GetError() + Excerpt(tok_line, tok_pos), tok_line, tok_pos);
        }
        NextChar();
        return;
      }
      // escape
      else if(nxt_char == L'\'') {
        switch(cur_char) {
        case L'n':
          tokens[index]->SetType(TOKEN_CHAR_LIT);
          tokens[index]->SetCharLit(L'\n');
          NextChar();
          NextChar();
          return;

        case L'r':
          tokens[index]->SetType(TOKEN_CHAR_LIT);
          tokens[index]->SetCharLit(L'\r');
          NextChar();
          NextChar();
          return;

        case L't':
          tokens[index]->SetType(TOKEN_CHAR_LIT);
          tokens[index]->SetCharLit(L'\t');
          NextChar();
          NextChar();
          return;

        case L'e':
          tokens[index]->SetType(TOKEN_CHAR_LIT);
          tokens[index]->SetCharLit(0x1b);
          NextChar();
          NextChar();
          return;

        case L'a':
          tokens[index]->SetType(TOKEN_CHAR_LIT);
          tokens[index]->SetCharLit(L'\a');
          NextChar();
          NextChar();
          return;

        case L'b':
          tokens[index]->SetType(TOKEN_CHAR_LIT);
          tokens[index]->SetCharLit(L'\b');
          NextChar();
          NextChar();
          return;

        case L'f':
          tokens[index]->SetType(TOKEN_CHAR_LIT);
          tokens[index]->SetCharLit(L'\f');
          NextChar();
          NextChar();
          return;

        case L'v':
          tokens[index]->SetType(TOKEN_CHAR_LIT);
          tokens[index]->SetCharLit(L'\v');
          NextChar();
          NextChar();
          return;

        case L'\\':
          tokens[index]->SetType(TOKEN_CHAR_LIT);
          tokens[index]->SetCharLit(L'\\');
          NextChar();
          NextChar();
          return;

        case L'\'':
          tokens[index]->SetType(TOKEN_CHAR_LIT);
          tokens[index]->SetCharLit(L'\'');
          NextChar();
          NextChar();
          return;

        case L'0':
          tokens[index]->SetType(TOKEN_CHAR_LIT);
          tokens[index]->SetCharLit(L'\0');
          NextChar();
          NextChar();
          return;

        // an escape the language does not have: consume it and the closing
        // quote so the scan resumes after the literal
        default: {
          const wchar_t unknown = cur_char;
          NextChar();
          NextChar();
          Reject(index, L"Unknown escape '\\" + std::wstring(1, unknown) + L"' in a character literal" + Excerpt(tok_line, tok_pos) +
                        L"\n\tValid escapes: \\n \\r \\t \\b \\a \\e \\f \\v \\0 \\\\ \\' and \\uXXXX / \\xXX", tok_line, tok_pos);
          return;
        }
        }
      }
      // error: the escape is not followed by the closing quote
      else {
        const wchar_t escaped = cur_char;
        Reject(index, L"Character literal is not closed: expected ' after '\\" + std::wstring(1, escaped) + L"'" + Excerpt(tok_line, tok_pos) +
                      L"\n\tA character literal holds one character; use double quotes for a string", tok_line, tok_pos);
        NextChar();
        return;
      }
    } else {
      // error: not exactly one character between the quotes
      if(nxt_char != L'\'') {
        if(cur_char == L'\'') {
          NextChar();
          Reject(index, L"Empty character literal ''" + Excerpt(tok_line, tok_pos) +
                        L"\n\tPut one character between the quotes, as in 'a'", tok_line, tok_pos);
          return;
        }

        // find the closing quote on this line, so the whole literal is one error
        size_t close = buffer_pos - 1;
        while(close < buffer_size && buffer[close] != L'\'' && buffer[close] != L'\n' && buffer[close] != EOB) {
          close++;
        }

        if(close < buffer_size && buffer[close] == L'\'') {
          const std::wstring content(buffer, buffer_pos - 1, close - (buffer_pos - 1));
          const size_t count = content.size();
          for(size_t k = 0; k < count; ++k) {
            NextChar();
          }
          // the closing quote
          NextChar();
          Reject(index, L"Character literal holds " + std::to_wstring(count) + L" characters: '" + content + L"'" +
                        Excerpt(tok_line, tok_pos) + L"\n\tA character literal is exactly one character. For text use double quotes: \"" +
                        content + L"\"", tok_line, tok_pos);
        }
        else {
          Reject(index, L"Character literal is not closed: expected ' after " + DescribeChar(cur_char) + Excerpt(tok_line, tok_pos) +
                        L"\n\tA character literal holds one character, as in 'a'; use double quotes for a string", tok_line, tok_pos);
          NextChar();
        }
        return;
      } else {
        tokens[index]->SetType(TOKEN_CHAR_LIT);
        tokens[index]->SetCharLit(cur_char);
        NextChar();
        NextChar();
        return;
      }
    }
  }
  // identifier
#ifdef _SYSTEM
  else if(iswalpha(cur_char) || cur_char == L'$' || cur_char == L'@') {
#else
  else if(iswalpha(cur_char) || cur_char == L'@') {
#endif
    // mark
    start_pos = buffer_pos - 1;

#ifdef _SYSTEM
    while((iswalpha(cur_char) || iswdigit(cur_char) || cur_char == L'_' || cur_char == L'@' || cur_char == L'$') && cur_char != EOB) {
#else
    while((iswalpha(cur_char) || iswdigit(cur_char) || cur_char == L'_' || cur_char == L'@') && cur_char != EOB) {
#endif
        NextChar();
      }
      // mark
      end_pos = buffer_pos - 1;
      // 'ab<ZWSP>cd' looks like one name and scans as two; a zero-width space is
      // otherwise treated as white space, so only one between name characters is an error
      if((cur_char == 0x200b || cur_char == 0xfeff) && (iswalnum(nxt_char) || nxt_char == L'_')) {
        const std::wstring written(buffer + start_pos, end_pos - start_pos);
        Reject(index, std::wstring(L"Invisible character ") + DescribeChar(cur_char) + L" inside a name, after '" + written +
                      L"'\n\tIt looks like one word but reads as two; delete it");
        // the rest of the word belongs to the same token, so it is not read again as a name
        while((iswalnum(cur_char) || cur_char == L'_' || cur_char == 0x200b || cur_char == 0xfeff) && cur_char != EOB) {
          NextChar();
        }
        return;
      }
      // check identifier
      CheckIdentifier(index);
      return;
    }
    // number
  else if(iswdigit(cur_char) || (cur_char == L'.' && iswdigit(nxt_char))) {
    int double_state = 0;
    int hex_state = 0;
    int bin_state = 0;
    bool oct_state = false;
    // a slot is reused: drop any reason left from the token it held before
    tokens[index]->SetError(L"");

    // mark
    start_pos = buffer_pos - 1;

    // test octal state: '0o17' (or '0O17'). The prefix is taken only when a
    // digit or '_' follows, so '0' next to a name starting with 'o' still
    // scans as 0 and that name.
    if(cur_char == L'0' && (nxt_char == L'o' || nxt_char == L'O') &&
       (iswdigit(nxt_nxt_char) || nxt_nxt_char == L'_')) {
      oct_state = true;
      NextChar();
      NextChar();
    }

    // test hex state
    if(cur_char == L'0' && (nxt_char == L'x' || nxt_char == L'X')) {
      hex_state = 1;
      NextChar();
    }

    // test bin state
    if(cur_char == L'0' && (nxt_char == L'b' || nxt_char == L'B')) {
      bin_state = 1;
      NextChar();
    }

    while(iswdigit(cur_char) || cur_char == L'.' || cur_char == L'_' ||
          // hex/bin format
          cur_char == L'x' || cur_char == L'X' || (cur_char >= L'a' && cur_char <= L'f') ||
          (cur_char >= L'A' && cur_char <= L'F') ||
          // unsigned suffix
          cur_char == L'u' || cur_char == L'U' ||
          // scientific format
          cur_char == L'e' || cur_char == L'E' ||
          (double_state == 2 && (cur_char == L'+' || cur_char == L'-') && iswdigit(nxt_char)))  {
      // unsigned suffix: terminates the literal, and is meaningless on a double
      if(cur_char == L'u' || cur_char == L'U') {
        if(double_state) {
          Reject(index, L"Unsigned suffix on a float literal: '" + NumberText() + L"'\n\tThe 'u' suffix is for integers, as in 255u; a float is always signed");
        }
        NextChar();
        break;
      }
      // decimal double
      else if(cur_char == L'.') {
        // error
        if(double_state || hex_state || bin_state || oct_state) {
          if(double_state) {
            Reject(index, L"A second '.' in a number: '" + NumberText() + L"'\n\tA float has one decimal point, as in 1.5");
          }
          else {
            Reject(index, std::wstring(L"A '.' in a ") + (hex_state ? L"hexadecimal" : bin_state ? L"binary" : L"octal") +
                          L" literal: '" + NumberText() + L"'\n\tOnly a decimal literal can have a fractional part");
          }
          NextChar();
          break;
        }
        double_state = 1;
      }
      else if(!hex_state && !bin_state && (cur_char == L'e' || cur_char == L'E')) {
        // error
        if(double_state != 1) {
          if(double_state == 0) {
            Reject(index, L"Exponent without a decimal point: '" + NumberText() + L"'\n\tWrite the number as a float, as in 1.0e3 (not 1e3)");
          }
          else {
            Reject(index, L"A second exponent in a float literal: '" + NumberText() + L"'\n\tA float has one exponent, as in 1.5e3");
          }
          NextChar();
          break;
        }
        double_state = 2;
      }
      else if(double_state == 2 && (cur_char == L'+' || cur_char == L'-')) {
        double_state++;
      }      
      // hex integer
      else if(cur_char == L'x' || cur_char == L'X') {
        // error
        if(double_state) {
          Reject(index, L"'x' in a float literal: '" + NumberText() + L"'\n\tA hexadecimal integer is written 0x1F, with no decimal point or exponent");
          NextChar();
          break;
        }

        if(hex_state == 1) {
          hex_state = 2;
        }
        else {
          hex_state = 1;
        }
      }
      // bin integer
      else if(cur_char == L'b' || cur_char == L'B') {
        // error
        if(double_state) {
          Reject(index, L"'b' in a float literal: '" + NumberText() + L"'\n\tA binary integer is written 0b1010, with no decimal point or exponent");
          NextChar();
          break;
        }

        if(bin_state == 1) {
          bin_state = 2;
        }
        else {
          bin_state = 1;
        }
      }

      // next character
      NextChar();
    }
    // mark
    end_pos = buffer_pos - 1;
    // state 1, 2 or 3
    if(!tokens[index]->GetError().empty()) {
      // the loop already said what is wrong with this number; parsing it would
      // only replace that with a vaguer message
    }
    else if(oct_state) {
      // any stray letter or '.' is left for ParseInteger to reject
      ParseInteger(index, 8);
    }
    else if(double_state > 0 && double_state < 4) {
      ParseDouble(index);
    }
    else if(hex_state == 2) {
      ParseInteger(index, 16);
    }
    else if(bin_state == 2) {
      ParseInteger(index, 2);
    }
    else if(hex_state || bin_state || double_state) {
      const std::wstring text(buffer + start_pos, end_pos - start_pos);
      const size_t bad = text.find_first_not_of(L"0123456789_.");
      if(bad != std::wstring::npos) {
        Reject(index, L"Invalid character " + DescribeChar(text[bad]) + L" in number '" + text +
                      L"'\n\tA name cannot start with a digit. Hex starts with '0x', binary with '0b', octal with '0o'; "
                      L"a float is digits with one '.' and an optional exponent such as e3");
      }
      else {
        Reject(index, L"Malformed number literal: '" + text +
                      L"'\n\tA number is digits (decimal), 0x then hex digits, 0b then 0 and 1, 0o then 0 to 7, or a float such as 1.5e3");
      }
    }
    else {
      ParseInteger(index);
    }

    // a rejected number is reported where it starts, whichever path rejected it, and is
    // one token: what is left of the word it was in goes with it
    if(!tokens[index]->GetError().empty()) {
      while(iswalnum(cur_char) || cur_char == L'_' || (cur_char == L'.' && iswdigit(nxt_char))) {
        NextChar();
      }
      tokens[index]->SetLineNbr(tok_line);
      tokens[index]->SetLinePos(tok_pos);
      tokens[index]->SetFileName(filename);
    }
    return;
  }
  // other
  else {
    tokens[index]->SetFileName(filename);
    tokens[index]->SetLineNbr(line_nbr);
    tokens[index]->SetLinePos((int)(line_pos - 1));
      
    switch(cur_char) {
    case L':':
      if(nxt_char == L'=') {
        NextChar();
        tokens[index]->SetType(TOKEN_ASSIGN);
        NextChar();
      } 
      else {
        tokens[index]->SetType(TOKEN_COLON);
        NextChar();
      }
      break;

    case L'-':
      if(nxt_char == L'>') {
        NextChar();
        tokens[index]->SetType(TOKEN_ASSESSOR);
        NextChar();
      } 
      else if(nxt_char == L'-') {
        NextChar();
        tokens[index]->SetType(TOKEN_SUB_SUB);
        NextChar();
      }
      else if(nxt_char == L'=') {
        NextChar();
        tokens[index]->SetType(TOKEN_SUB_ASSIGN);
        NextChar();
      } 
      else {
        tokens[index]->SetType(TOKEN_SUB);
        NextChar();
      }
      break;
        
    case L'!':
      if(alt_syntax && nxt_char == L'=') {
        NextChar();
        tokens[index]->SetType(TOKEN_NEQL);
        NextChar();
      }
      else if(alt_syntax) {
        tokens[index]->SetType(TOKEN_NOT);
        NextChar();
      }
      else {
        Reject(index, L"Unexpected '!': Objeck has no '!' operator\n\tFor 'not equal' write '<>' (a <> b); for logical not put '<>' in front of the value (<>done)");
        NextChar();
      }
      break;
        
    case L'{':
      tokens[index]->SetType(TOKEN_OPEN_BRACE);
      NextChar();
      break;

    case L'.':
      tokens[index]->SetType(TOKEN_PERIOD);
      NextChar();
      break;

    case L'~':
      tokens[index]->SetType(TOKEN_TILDE);
      NextChar();
      break;

    case L'\\':
      tokens[index]->SetType(TOKEN_BACK_SLASH);
      NextChar();
      break;

    case L'}':
      tokens[index]->SetType(TOKEN_CLOSED_BRACE);
      NextChar();
      break;

    case L'[':
      tokens[index]->SetType(TOKEN_OPEN_BRACKET);
      NextChar();
      break;

    case L']':
      tokens[index]->SetType(TOKEN_CLOSED_BRACKET);
      NextChar();
      break;

    case L'(':
      tokens[index]->SetType(TOKEN_OPEN_PAREN);
      NextChar();
      break;

    case L')':
      tokens[index]->SetType(TOKEN_CLOSED_PAREN);
      NextChar();
      break;

    case L',':
      tokens[index]->SetType(TOKEN_COMMA);
      NextChar();
      break;

    case L';':
      tokens[index]->SetType(TOKEN_SEMI_COLON);
      NextChar();
      break;

    case L'^':
      tokens[index]->SetType(TOKEN_HAT);
      NextChar();
      break;

    case L'&':
      if(alt_syntax && nxt_char == L'&') {
        NextChar();
        tokens[index]->SetType(TOKEN_AND);
        NextChar();
      }
      else {
        tokens[index]->SetType(TOKEN_AND);
        NextChar();
      }
      break;
        
    case L'|':
      if(alt_syntax && nxt_char == L'|') {
        NextChar();
        tokens[index]->SetType(TOKEN_OR);
        NextChar();
      }
      else {
        tokens[index]->SetType(TOKEN_OR);
        NextChar();
      }
      break;

    case L'?':
      if(nxt_char == L'?') {
        NextChar();
        tokens[index]->SetType(TOKEN_QUESTION_QUESTION);
        NextChar();
      }
      // '?->' is the nil-safe accessor: the language's own '->' with a guard
      // prefix. It scans as a plain accessor carrying a flag, so every existing
      // Match(TOKEN_ASSESSOR) site keeps working untouched.
      //
      // Requiring both '-' and '>' keeps a negative ternary branch intact:
      // 'a ?-b : c' has nxt_nxt_char == 'b', so it stays a ternary.
      else if(nxt_char == L'-' && nxt_nxt_char == L'>') {
        NextChar();
        NextChar();
        tokens[index]->SetType(TOKEN_ASSESSOR);
        tokens[index]->SetNilSafe(true);
        NextChar();
      }
      else {
        tokens[index]->SetType(TOKEN_QUESTION);
        NextChar();
      }
      break;

    case L'=':
      if(alt_syntax) {
        if(nxt_char == L'=') {
          NextChar();
          tokens[index]->SetType(TOKEN_EQL);
          NextChar();
        }
        else {
          tokens[index]->SetType(TOKEN_ASSIGN);
          NextChar();
        }
      }
      else if(nxt_char == L'>') {
        NextChar();
        tokens[index]->SetType(TOKEN_LAMBDA);
        NextChar();
      }
      else {
        tokens[index]->SetType(TOKEN_EQL);
        NextChar();
      }
      break;

    case L'<':
      if(nxt_char == L'>') {
        NextChar();
        if(alt_syntax) {
          Reject(index, L"Unexpected '<>' in the alternative syntax\n\tFor 'not equal' write '!=' here");
          NextChar();
        }
        else {
          tokens[index]->SetType(TOKEN_NEQL);
          NextChar();
        }
      } 
      else if(nxt_char == L'=') {
        NextChar();
        tokens[index]->SetType(TOKEN_LEQL);
        NextChar();
      } 
      else if(nxt_char == L'<') {
        NextChar();          
        tokens[index]->SetType(TOKEN_SHL);
        NextChar();
      }
      else {
        tokens[index]->SetType(TOKEN_LES);
        NextChar();
      }
      break;

    case L'>':
      if(nxt_char == L'=') {
        NextChar();
        tokens[index]->SetType(TOKEN_GEQL);
        NextChar();
      }
      else if(nxt_char == L'>') {
        NextChar();
        // '>>>' is the logical (unsigned) shift; '>>' keeps the sign bit
        if(nxt_char == L'>') {
          NextChar();
          tokens[index]->SetType(TOKEN_SHR_UNSIGNED);
          NextChar();
        }
        else {
          tokens[index]->SetType(TOKEN_SHR);
          NextChar();
        }
      }
      else {
        tokens[index]->SetType(TOKEN_GTR);
        NextChar();
      }
      break;

    case L'+':
      if(nxt_char == L'=') {
        NextChar();
        tokens[index]->SetType(TOKEN_ADD_ASSIGN);
        NextChar();
      }
      else if(nxt_char == L'+') {
        NextChar();
        tokens[index]->SetType(TOKEN_ADD_ADD);
        NextChar();
      }
      else {
        tokens[index]->SetType(TOKEN_ADD);
        NextChar();
      }
      break;

    case L'*':
      if(nxt_char == L'=') {
        NextChar();
        tokens[index]->SetType(TOKEN_MUL_ASSIGN);
        NextChar();
      }
      else {
        tokens[index]->SetType(TOKEN_MUL);
        NextChar();
      }
      break;
        
    case L'/':
      if(nxt_char == L'=') {
        NextChar();
        tokens[index]->SetType(TOKEN_DIV_ASSIGN);
        NextChar();
      }
      else {
        tokens[index]->SetType(TOKEN_DIV);
        NextChar();
      }
      break;

    case L'%':
      tokens[index]->SetType(TOKEN_MOD);
      NextChar();
      break;
        
      // L'≠':
    case 0x2260:
      tokens[index]->SetType(TOKEN_NEQL);
      NextChar();
      break;

      // L'←':
    case 0x2190:
      tokens[index]->SetType(TOKEN_ASSIGN);
      NextChar();
      break;

    // L'→':
    case 0x2192:
      tokens[index]->SetType(TOKEN_ASSESSOR);
      NextChar();
      break;

      // L'≤':
    case 0x2264:
      tokens[index]->SetType(TOKEN_LEQL);
      NextChar();
      break;

      // L'≥':
    case 0x2265:
      tokens[index]->SetType(TOKEN_GEQL);
      NextChar();
      break;

    case EOB:
      tokens[index]->SetType(TOKEN_END_OF_STREAM);
      break;

    case 0xfffd:
      // the decoder's stand-in for a byte sequence that is not UTF-8 (it used to read as the end of the file)
      Reject(index, L"Invalid UTF-8: the source has a byte sequence that is not valid UTF-8 text (it reads as U+FFFD)\n\tSave the file as UTF-8");
      NextChar();
      break;

    default: {
      std::wstring msg = L"Unexpected character " + DescribeChar(cur_char);
      // a character outside the 16-bit range arrives as two surrogate halves: one character, one error
      bool surrogate_pair = false;
      if(sizeof(wchar_t) == 2 && cur_char >= 0xD800 && cur_char <= 0xDBFF && nxt_char >= 0xDC00 && nxt_char <= 0xDFFF) {
        wchar_t code[24];
        swprintf(code, 24, L"U+%X", 0x10000 + (((unsigned int)cur_char - 0xD800) << 10) + ((unsigned int)nxt_char - 0xDC00));
        msg = std::wstring(L"Unexpected character ") + code;
        surrogate_pair = true;
      }
      switch(cur_char) {
      case 0x2018: case 0x2019:
        msg += L"\n\tThis is a typographic single quote; use a straight ' for a character literal";
        break;
      case 0x201C: case 0x201D:
        msg += L"\n\tThis is a typographic double quote; use a straight \" for a string literal";
        break;
      case 0x00A0:
        msg += L"\n\tThis is a non-breaking space; replace it with an ordinary space";
        break;
      case 0x2400:
        if(nul_replaced) {
          msg = L"Unexpected NUL byte (U+0000) in the source\n\tA NUL is not text; the file may be binary, damaged or saved in UTF-16 (save it as UTF-8)";
        }
        break;
      case 0x2013: case 0x2014:
        msg += L"\n\tThis is a typographic dash; use a plain '-' for subtraction";
        break;
      case L'`':
        msg += L"\n\tObjeck has no backtick quoting; use double quotes for a string";
        break;
      case L'$':
        msg += L"\n\t'$' is only valid directly before a string's opening quote, as in $\"text\"";
        break;
      default:
        break;
      }
      Reject(index, msg);
      NextChar();
      if(surrogate_pair) {
        NextChar();
      }
      break;
    }
    }
    return;
  }
}

/****************************
 * How a token reads in an
 * error message
 ****************************/
std::wstring Scanner::DescribeToken(Token* token) const
{
  switch(token->GetType()) {
  case TOKEN_END_OF_STREAM: return L"end of file";
  case TOKEN_IDENT: return L"identifier '" + token->GetIdentifier() + L"'";
  case TOKEN_INT_LIT: return L"integer literal";
  case TOKEN_FLOAT_LIT: return L"float literal";
  case TOKEN_CHAR_LIT: return L"character literal";
  case TOKEN_CHAR_STRING_LIT: return L"string literal";
  case TOKEN_OPEN_PAREN: return L"'('";
  case TOKEN_CLOSED_PAREN: return L"')'";
  case TOKEN_OPEN_BRACKET: return L"'['";
  case TOKEN_CLOSED_BRACKET: return L"']'";
  case TOKEN_OPEN_BRACE: return L"'{'";
  case TOKEN_CLOSED_BRACE: return L"'}'";
  case TOKEN_COLON: return L"':'";
  case TOKEN_COMMA: return L"','";
  case TOKEN_ASSIGN: return L"':='";
  case TOKEN_SEMI_COLON: return L"';'";
  case TOKEN_ASSESSOR: return L"'->'";
  case TOKEN_TILDE: return L"'~'";
  case TOKEN_PERIOD: return L"'.'";
  case TOKEN_ADD: return L"'+'";
  case TOKEN_SUB: return L"'-'";
  case TOKEN_MUL: return L"'*'";
  case TOKEN_DIV: return L"'/'";
  case TOKEN_MOD: return L"'%'";
  case TOKEN_EQL: return L"'='";
  case TOKEN_NEQL: return L"'<>'";
  case TOKEN_LES: return L"'<'";
  case TOKEN_GTR: return L"'>'";
  case TOKEN_LEQL: return L"'<='";
  case TOKEN_GEQL: return L"'>='";
  case TOKEN_LAMBDA: return L"'=>'";
  case TOKEN_QUESTION: return L"'?'";
  case TOKEN_UNKNOWN:
  case TOKEN_BAD_CHAR_STRING_LIT:
    return L"";
  default:
    break;
  }

  // a keyword is found by the word that scans to it
  for(std::unordered_map<std::wstring, ScannerTokenType>::const_iterator iter = ident_map.begin(); iter != ident_map.end(); ++iter) {
    if(iter->second == token->GetType()) {
      return L"keyword '" + iter->first + L"'";
    }
  }

  return L"";
}
