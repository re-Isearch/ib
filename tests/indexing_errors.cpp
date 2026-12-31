#include "error.hxx"
#include <cstdlib>
#include <cstring>

// error.cxx normally gets this optional callback from the IB library.
extern "C" {
const char* (*__Private_IB_ErrorMessage)(int) = nullptr;
}

static void require(bool ok, const char* message)
{
  if (!ok) { std::cerr << message << '\n'; std::exit(1); }
}

int main()
{
  Z3950_ERROR error;
  error.SetErrorCode(109);
  require(std::strcmp(error.ErrorMessage(), "Database unavailable") == 0,
          "Z39.50 database-unavailable diagnostic must remain intact");
  error.SetErrorCode(IB_ERROR_INDEX_FIELD_DATA);
  require(error.GetErrorCode() == IB_ERROR_INDEX_FIELD_DATA &&
          std::strcmp(error.ErrorMessage(), "Could not index all field data") == 0,
          "field indexing failure needs its own nonzero diagnostic");
  error.SetErrorCode(2);
  require(std::strcmp(error.ErrorMessage(), "Temporary system error") == 0,
          "a subsequent system error must supersede a field error");
  error.SetErrorCode(0);
  require(error.GetErrorCode() == 0, "a new operation can clear stale errors");
  std::cout << "Indexing error diagnostics passed\n";
}
