/*
Copyright (c) 2020-21 Project re-Isearch and its contributors: See CONTRIBUTORS.
It is made available and licensed under the Apache 2.0 license: see LICENSE
*/
#include <iostream>

using namespace std;

// IB-local indexing diagnostics, outside the Z39.50 diagnostic space.
constexpr int IB_ERROR_INDEX_FIELD_DATA = -1001;

class Z3950_ERROR {
public:
  Z3950_ERROR();
  ~Z3950_ERROR();

  Z3950_ERROR& operator=(const Z3950_ERROR& OtherError);

  friend ostream& operator <<(ostream& os, const Z3950_ERROR& Error);

  Z3950_ERROR& operator = (int Error) { SetErrorCode(Error); return *this; }
  const char *c_str() const { return ErrorMessage(); }
  operator int() const { return errorCode; }

  int         SetErrorCode(int Error);
  int         GetErrorCode() const;
  const char *ErrorMessage() const;
  static const char *ErrorMessage(int ErrorCode);
private:
  int errorCode;
};
