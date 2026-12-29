/* Check that get_exe_path(), which has different code for each system, names
 * this program whatever the current directory is. */

#undef NDEBUG
#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#ifdef _WIN32
#include <direct.h>
#define chdir _chdir
#else
#include <unistd.h>
#endif

#include "util.h"

int main(void) {
  char path[2048];
  assert(chdir("/") == 0);
#ifdef __OpenBSD__
  assert(!get_exe_path(path, sizeof path));
#else
  assert(get_exe_path(path, sizeof path));
  printf("%s\n", path);
  assert(strstr(path, "test_exe_path") != NULL);
  FILE *fp = fopen(path, "rb");
  assert(fp != NULL);
  fclose(fp);

  char small[8];
  assert(!get_exe_path(small, sizeof small));
#endif
  return 0;
}
