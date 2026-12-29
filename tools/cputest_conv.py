# Converts a SingleStepTests 68000 file (.json.gz) into the line format read by
# sb2cputest, written to stdout:
#   T <name>
#   I d0..d7 a0..a6 usp ssp sr pc pf0 pf1 <n> addr val ...   (initial state)
#   F d0..d7 a0..a6 usp ssp sr pc <n> addr val ...           (final state)
#   L <cycles> <addrerr 0/1>
import gzip
import json
import sys

REGS = ["d0", "d1", "d2", "d3", "d4", "d5", "d6", "d7",
        "a0", "a1", "a2", "a3", "a4", "a5", "a6", "usp", "ssp", "sr", "pc"]


def state(s, prefetch):
    v = [str(s[r]) for r in REGS]
    if prefetch:
        v += [str(p) for p in s["prefetch"]]
    v.append(str(len(s["ram"])))
    for a, b in s["ram"]:
        v += [str(a), str(b)]
    return " ".join(v)


def main():
    out = sys.stdout
    for t in json.load(gzip.open(sys.argv[1])):
        # Address errors fetch the vector at 0x0c; the CPU core does not model them.
        addrerr = any(x[0] in "rw" and x[3] in (12, 13, 14, 15) and x[4] == ".w" for x in t["transactions"])
        out.write("T " + t["name"].replace(" ", "_") + "\n")
        out.write("I " + state(t["initial"], True) + "\n")
        out.write("F " + state(t["final"], False) + "\n")
        out.write("L %d %d\n" % (t["length"], 1 if addrerr else 0))


if __name__ == "__main__":
    main()
