#!/usr/bin/env python3
"""Which packages an app needs that rpms.lock does not have yet, from
Jolla's own repository metadata (primary.xml of the 1.1.6.27 release and
jolla-apps repositories; nothing is downloaded but those two indexes).

  resolve.py PRIMARY.xml[,BASEURL] ... --want NAME [NAME ...] [--lock rpms.lock] [--lines]

Each PRIMARY.xml comes with the base URL its <location href> is relative to
(after a comma). Prints, for the wanted names together, the packages to add
(name, size, licence) and, with --lines, rpms.lock lines for them (name,
version, URL, sha256, size, licence). A requirement nothing provides is
listed as missing and stops nothing: some are rpmlib() or optional.
"""
import os, sys, xml.etree.ElementTree as ET

NS = {"c": "http://linux.duke.edu/metadata/common", "rpm": "http://linux.duke.edu/metadata/rpm"}
HERE = os.path.dirname(os.path.abspath(__file__))


def load(path, base):
    pk = []
    for p in ET.parse(path).getroot().findall("c:package", NS):
        if p.find("c:arch", NS).text not in ("armv7hl", "noarch"):
            continue
        f = p.find("c:format", NS)
        v = p.find("c:version", NS)
        pk.append({
            "name": p.find("c:name", NS).text,
            "ver": "%s-%s" % (v.get("ver"), v.get("rel")),
            "url": base.rstrip("/") + "/" + p.find("c:location", NS).get("href"),
            "sha": p.find("c:checksum", NS).text,
            "size": int(p.find("c:size", NS).get("package")),
            "lic": (f.find("rpm:license", NS).text or "").replace(" ", "_"),
            "req": [e.get("name") for e in f.findall("rpm:requires/rpm:entry", NS)],
            "prov": [e.get("name") for e in f.findall("rpm:provides/rpm:entry", NS)]
                    + [x.text for x in f.findall("c:file", NS)],
        })
    return pk


def main():
    a = sys.argv[1:]
    want = a[a.index("--want") + 1:] if "--want" in a else []
    want = [w for w in want if not w.startswith("--")]
    lockp = a[a.index("--lock") + 1] if "--lock" in a else os.path.join(HERE, "rpms.lock")
    srcs = [x for x in a[:a.index("--want")] if not x.startswith("--")] if "--want" in a else []
    pk = []
    for s in srcs:
        path, _, base = s.partition(",")
        pk += load(path, base)
    have = {l.split()[0] for l in open(lockp) if l.strip() and not l.startswith("#")}
    todo, seen, missing = list(want), set(), set()
    by_name = {}
    prov = {}
    for p in pk:
        by_name.setdefault(p["name"], p)	# the first index wins (release before apps)
        for x in p["prov"] + [p["name"]]:
            prov.setdefault(x, []).append(p["name"])

    def provider(r):
        # a package the image already has, if one provides it; else the first
        who = prov.get(r)
        if not who:
            return None
        return next((w for w in who if w in have or w in seen), who[0])
    while todo:
        n = todo.pop()
        if n in seen:
            continue
        seen.add(n)
        p = by_name.get(n)
        if not p:
            missing.add(n)
            continue
        for r in p["req"]:
            if r.startswith("rpmlib(") or r.startswith("config("):
                continue
            who = provider(r)
            if who is None:
                missing.add(r)
            elif who not in seen:
                todo.append(who)
    add = sorted(n for n in seen if n not in have and n in by_name)
    total = sum(by_name[n]["size"] for n in add)
    print("wanted: %s" % " ".join(want))
    print("new packages: %d, %.1f MB to download" % (len(add), total / 1e6))
    for n in add:
        p = by_name[n]
        print("  %-44s %9d %s" % (n, p["size"], p["lic"]))
    if missing:
        print("not provided by anything here: %s" % " ".join(sorted(missing)))
    if "--lines" in a:
        for n in add:
            p = by_name[n]
            print("%s %s %s sha256:%s %d %s" % (n, p["ver"], p["url"], p["sha"], p["size"], p["lic"]))


if __name__ == "__main__":
    main()
