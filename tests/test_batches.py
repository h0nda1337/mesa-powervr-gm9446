# SPDX-License-Identifier: MIT
"""Exercise the exact lookup hunk on a synthetic list, without Vulkan or ADB."""
from pathlib import Path
import re
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]


class LookupTests(unittest.TestCase):
    def test_two_callers(self):
        patch = (ROOT / "patches/1104-zink-batch-lookup.patch").read_text(encoding="utf-8")
        self.assertEqual(patch.count("= find_batch_by_id(ctx, batch_id);"), 2)
        self.assertEqual(patch.count("-         if (!bs->fence.batch_id ||"), 2)

    def test_lookup_including_wrap(self):
        cc = shutil.which("cc") or shutil.which("clang") or shutil.which("gcc")
        if not cc:
            self.skipTest("a host C compiler is needed for the linked-list test")
        patch = (ROOT / "patches/1104-zink-batch-lookup.patch").read_text(encoding="utf-8")
        added = "\n".join(s[1:] for s in patch.splitlines() if s.startswith("+"))
        start = added.index("static struct zink_batch_state *\nfind_batch_by_id")
        lookup = added[start:added.index("\n}", start) + 2]
        removed = "\n".join(s[1:] for s in patch.splitlines() if s.startswith("-"))
        old_loops = re.findall(r"for \(bs = ctx->batch_states;.*?\n      }", removed, re.S)
        self.assertEqual(len(old_loops), 2)
        self.assertEqual(old_loops[0], old_loops[1])
        program = r"""
#include <stdint.h>
#include <stddef.h>
#include <assert.h>
struct zink_batch_state {
   struct { uint32_t batch_id; } fence;
   struct zink_batch_state *next;
};
struct zink_context { struct zink_batch_state *batch_states; };
static struct zink_batch_state *
previous(struct zink_context *ctx, uint32_t batch_id)
{
   struct zink_batch_state *bs;
""" + old_loops[0] + r"""
   return bs && bs->fence.batch_id == batch_id ? bs : NULL;
}
""" + lookup + r"""
int main(void)
{
   struct zink_batch_state c = { {11}, NULL };
   struct zink_batch_state b = { {8}, &c };
   struct zink_batch_state a = { {4}, &b };
   struct zink_context ctx = { &a };
   /* The old callers kept a fast path for the newest fence. Here we
    * isolate the search for submitted but older IDs. */
   assert(previous(&ctx, 4) == NULL);
   assert(previous(&ctx, 8) == NULL);
   assert(find_batch_by_id(&ctx, 4) == &a);
   assert(find_batch_by_id(&ctx, 8) == &b);
   assert(find_batch_by_id(&ctx, 11) == &c);
   assert(!find_batch_by_id(&ctx, 7));
   a.fence.batch_id = UINT32_MAX;
   b.fence.batch_id = 1;
   assert(find_batch_by_id(&ctx, UINT32_MAX) == &a);
   assert(find_batch_by_id(&ctx, 1) == &b);
   assert(!find_batch_by_id(&ctx, 2));
   ctx.batch_states = NULL;
   assert(!find_batch_by_id(&ctx, 1));
   return 0;
}
"""
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp)
            (path / "lookup.c").write_text(program, encoding="utf-8")
            binary = path / "lookup.exe"
            subprocess.run([cc, "-std=c11", "-Wall", "-Wextra", "-Werror",
                            "lookup.c", "-o", str(binary)], cwd=path, check=True)
            subprocess.run([str(binary)], cwd=path, check=True, timeout=10)


if __name__ == "__main__":
    unittest.main()
