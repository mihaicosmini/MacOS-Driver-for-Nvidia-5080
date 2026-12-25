"""Runs the functions of plugin/nvmtl_air_math.h on the card and compares them with the exact result, with fast math on and
off, for float and half, as a scalar and as a vector of three. Needs the driver and a card, so it is not one of the host
tests. NM_TEST_PLUGIN=<path to a built plugin> tests that one instead of the installed one. The limits are in units of the
last place; "worst" is what was measured, "refused" a kernel that got no pipeline."""
import math, os, pathlib, random, shutil, struct, subprocess, sys, tempfile

T = tempfile.mkdtemp(); here = pathlib.Path(__file__).parent; runner = T + "/runner"
subprocess.run(["clang", "-fobjc-arc", "-w", "-framework", "Metal", "-framework", "Foundation", "-framework", "IOKit",
                str(here / "check_int_builtins.m"), "-o", runner], check=True)
nan, inf = math.nan, math.inf


def cast(fmt, x):
    try:
        return struct.unpack(fmt, struct.pack(fmt, x))[0]
    except OverflowError:
        return math.copysign(inf, x)


def step(a, b, half):
    if a == b:
        return b
    f, u = ("<e", "<H") if half else ("<f", "<I")
    if a == 0:
        return math.copysign(struct.unpack(f, struct.pack(u, 1))[0], b)
    n = struct.unpack(u, struct.pack(f, a))[0] + (1 if (a < b) == (a > 0) else -1)
    return struct.unpack(f, struct.pack(u, n))[0]


# expression: (reference, limit for float, limit for half, largest |a|)
big = 1e30
F = {
    "tanh(a)": (lambda a, b, h: math.tanh(a), 8, 1, big),
    "sinh(a)": (lambda a, b, h: math.sinh(a) if abs(a) < 700 else math.copysign(inf, a), 128, 1, big),
    "cosh(a)": (lambda a, b, h: math.cosh(a) if abs(a) < 700 else inf, 128, 1, big),
    "asinh(a)": (lambda a, b, h: math.asinh(a), 8, 1, big),
    "acosh(a)": (lambda a, b, h: math.acosh(a) if a >= 1 else nan, 32, 1, big),
    "atanh(a)": (lambda a, b, h: math.atanh(a) if abs(a) < 1 else None, 8, 1, big),
    "atan2(a,b)": (lambda a, b, h: math.atan2(a, b), 400, 1, 1e6),
    "fmod(a,b)": (lambda a, b, h: math.fmod(a, b) if b and abs(a / b) < 2048 else None, 1, 1, 2000),
    "nextafter(a,b)": (step, 0, 0, big),
    "ldexp(a,3)": (lambda a, b, h: a * 8, 0, 0, 1e6),
    "sinpi(a)": (lambda a, b, h: math.sin(math.pi * math.fmod(a, 2)) if .01 < abs(a - round(a)) else None, 512, 8, 8),
    "cospi(a)": (lambda a, b, h: math.cos(math.pi * math.fmod(a, 2)) if abs(abs(math.fmod(a, 1)) - .5) > .01 else None, 512, 8, 8),
    "tanpi(a)": (lambda a, b, h: math.tan(math.pi * math.fmod(a, 1)) if min(abs(a - round(a)), abs(abs(math.fmod(a, 1)) - .5)) > .01 else None, 1024, 8, 8),
}
random.seed(3); N = 1024
X = [(a, b) for a in (0., -0.) for b in (0., -0., 1., -1.)] + [(245., 245.), (-510., -510.), (510., 255.), (10., 3.), (-7., 7.), (1e-5, 1.),
     (1e-3, 1.), (1e-2, 1.), (89., 1.), (89.2, 1.), (-89.3, 1.), (200., 1.), (1e10, 1.), (1e20, 1.), (65504., 1.), (-65504., 1.), (-2e9, 1.)]
while len(X) < N:
    k = len(X) % 4
    X.append((float(random.randint(-2000, 2000)), float(random.randint(1, 300) * random.choice((-1, 1)))) if k == 0 else
             (random.uniform(-1, 1), random.uniform(-9, 9)) if k == 1 else (random.uniform(-90, 90), random.uniform(-9, 9)) if k == 2 else
             (random.uniform(1, 300), random.uniform(-300, 300)))
rows = [(cast("<f", a), cast("<f", b), cast("<e", a), cast("<e", b)) for a, b in X]
open(T + "/in", "wb").write(b"".join(struct.pack("<ffee12x", *r) for r in rows))
src = "#include <metal_stdlib>\nusing namespace metal;struct I{float a,b;half c,d;uint pad[3];};\n"
K = {}
for i, e in enumerate(F):
    for t in ("float", "half"):
        for n in (1, 3):
            k = f"k{i}_{t}_{n}"; K[k] = (e, t, n); f = "ab" if t == "float" else "cd"
            g = [f"T(I_[i].{c})" if n == 1 else f"T(I_[i].{c},I_[(i+1)%{N}].{c},I_[(i+2)%{N}].{c})" for c in f]
            x = e if n == 1 else e.replace(",3)", ",int3(3))")
            src += (f"kernel void {k}(device const I*I_[[buffer(0)]],device float4*O[[buffer(1)]],uint i[[thread_position_in_grid]])"
                    f"{{typedef {t if n == 1 else t + '3'} T;T a={g[0]},b={g[1]};T r={x};O[i]=float4({'float(r),0,0,0' if n == 1 else 'float3(r),0'});}}\n")
open(T + "/s.metal", "w").write(src)
failed = 0
for fast in (0, 1):
    out = f"{T}/o{fast}"; os.mkdir(out); env = dict(os.environ); env.pop("FAST_MATH", None)
    if fast:
        env["FAST_MATH"] = "1"
    log = subprocess.run([runner, T + "/s.metal", T + "/in", out, "16"], env=env, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL).stdout.decode()
    if "COMPILE" in log:
        sys.exit(log[:2000])
    for k, (e, t, n) in K.items():
        what = f"{'fast   ' if fast else 'precise'} {e} {t}{'' if n == 1 else n}"
        if not os.path.exists(f"{out}/{k}"):
            print("FAIL", what, "refused"); failed += 1; continue
        d = open(f"{out}/{k}", "rb").read(); ref, uf, uh, top = F[e]; half = t == "half"; worst, at = 0, None
        for i in range(N):
            o = struct.unpack_from("<4f", d, i * 16)
            for j in range(n):
                a, b = rows[(i + j) % N][2 * half:2 * half + 2]
                if not abs(a) <= top or not math.isfinite(b):
                    continue
                w = ref(a, b, half)
                if w is None or (w != w and fast):   # fast math promises nothing about NaN
                    continue
                q = cast("<e" if half else "<f", w); g = o[j]
                if g == q and (g or math.copysign(1, g) == math.copysign(1, q) or fast) or g != g and q != q:
                    continue
                if math.isfinite(g) and math.isfinite(q) and q:
                    err = abs(g - w) / 2. ** (max(math.frexp(q)[1], -13 if half else -125) - (11 if half else 24))
                else:
                    err = inf
                if err > worst:
                    worst, at = err, (a, b, g, w)
        bad = worst > max(uh if half else uf, .51); failed += bad
        if bad or "-v" in sys.argv:
            print("FAIL" if bad else "ok  ", what, f"worst {worst:.3g}", "a=%.7g b=%.7g got %.7g want %.7g" % at if at else "")
print(2 * len(K), "kernels,", failed, "failed"); shutil.rmtree(T); sys.exit(failed != 0)
