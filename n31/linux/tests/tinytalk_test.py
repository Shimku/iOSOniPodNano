#!/usr/bin/env python3
"""TinyTalk 2's C engine (initramfs/tinytalk.c) against the numpy reference
(tools/tinytalk2.py) on the same TTK2 file, on the host:
  - the tokenizer gives the same ids for a set of strings;
  - the 5 largest logits after a prompt are the same tokens, values within
    a small tolerance (float sums in another order);
  - greedy replies are the same text, and a second turn keeps the first.

  python3 tests/tinytalk_test.py MODEL.ttk2   (made by tinytalk2.py convert)
"""
import os, subprocess, sys, tempfile

L = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(L, "tools"))
import tinytalk2  # noqa: E402

MODEL = os.path.abspath(sys.argv[1])
fails = []


def check(ok, what):
    print(("ok   " if ok else "FAIL ") + what)
    if not ok:
        fails.append(what)


f = tinytalk2.TTK2File(MODEL)
tok = tinytalk2.Tok.__new__(tinytalk2.Tok)
tok.bytes, tok.merges = f.bytes, f.merges
tok.rank = {p: i for i, p in enumerate(f.merges)}
tok.byte_id = {f.bytes[i][0]: i for i in range(256)}

with tempfile.TemporaryDirectory() as d:
    host = os.path.join(d, "tinytalk_host")
    subprocess.run(["cc", "-O2", "-Wall", "-Wextra", "-Werror", "-o", host,
                    os.path.join(L, "tests", "tinytalk_host.c"), os.path.join(L, "initramfs", "tinytalk.c"), "-lm"],
                   check=True)

    def run(*a):
        return subprocess.run([host, MODEL, *a], check=True, capture_output=True, text=True).stdout

    for s in ["hi", "Hello, world!", "what sound does a dog make?", "I'm   fine,  thanks!!\n\nok",
              "User: hi\nBot:", "don't you'll we're 123 4567 a1b2", "  leading and trailing  ",
              "tabs\tand\nnew lines", "été café", "<|endoftext|>"]:
        c = [int(x) for x in run("tok", s).split()]
        p = tok.encode(s)
        check(c == p, "tokens of %r: %d ids%s" % (s[:30], len(p), "" if c == p else " (C %s, py %s)" % (c[:8], p[:8])))

    for prompt in ["User: what sound does a dog make?\nBot:", "User: hi, how are you?\nBot:"]:
        c = [l.split() for l in run("logits", prompt).strip().split("\n")]
        ids = tok.encode(prompt)
        lg = tinytalk2.forward(f.w, f.cfg, ids)[-1]
        import numpy as np
        top = list(np.argsort(-lg)[:5])
        check([int(x[0]) for x in c] == [int(i) for i in top], "top-5 tokens after %r" % prompt[6:30])
        diff = max(abs(float(x[1]) - float(lg[int(x[0])])) for x in c)
        check(diff < 2e-3, "top-5 logits within 0.002 (largest difference %.5f)" % diff)

    for msg in ["what sound does a dog make?", "hi, how are you?", "what is the capital of france?"]:
        c = run("chat", "-t", "0", msg).split("\n")[0].split(": ", 1)[1]
        ids = tok.encode("User: %s\nBot:" % msg)
        out = []
        for _ in range(40):
            nxt = int(np.argmax(tinytalk2.forward(f.w, f.cfg, ids)[-1]))
            if nxt == f.eot:
                break
            ids.append(nxt)
            out.append(nxt)
        want = tok.decode(out).lstrip(" ")
        check(c == want, "greedy reply to %r: %r" % (msg, c))

    two = run("chat", "-t", "0", "hi, how are you?", "what sound does a cat make?").strip().split("\n")
    check(len(two) == 4 and int(two[3].split()[1]) > int(two[1].split()[1]), "second turn keeps the first (%s, %s)" % (two[1], two[3]))
    print("  " + two[2])

print("%s: %d failure(s)" % ("FAILED" if fails else "PASSED", len(fails)))
sys.exit(1 if fails else 0)
