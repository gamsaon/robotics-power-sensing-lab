"""Exercise the firmware on a PC. Only the Arduino and Wire interfaces are fake."""
import json
from pathlib import Path
import subprocess
from tempfile import TemporaryDirectory

ROOT = Path(__file__).resolve().parents[1]
# Bus count, signed shunt count, success of shunt register reads.
SAMPLES = [(9600, 0, 1), (9600, 80, 1), (9600, 3000, 1),
           (9600, 3000, 1), (9600, 0, 0), (9600, -3000, 1)]


def replay(samples=SAMPLES, commands=()):
    with TemporaryDirectory() as temp:
        exe = Path(temp) / "replay"
        subprocess.run(["g++", "-std=c++17", "-Itests/host", "src/main.cpp",
                        "tests/host/replay.cpp", "-o", exe], cwd=ROOT, check=True)
        text = "".join(f"{bus} {shunt} {ok}\n" for bus, shunt, ok in samples)
        result = subprocess.run([exe, *commands], input=text, text=True,
                                check=True, stdout=subprocess.PIPE)
    return [json.loads(line) for line in result.stdout.splitlines()]


def test_filter_and_read_failure():
    rows = replay()
    assert [r["ina_ok"] for r in rows] == [1, 1, 1, 1, 0, 1]
    assert [r["bus_v"] for r in rows] == [12.0] * 6
    assert [r["current_a_raw"] for r in rows] == [0, 0, .15, .15, 0, -.15]
    assert [r["current_a"] for r in rows] == [0, 0, .027, .049, .049, .013]
    assert [r["power_w"] for r in rows] == [0, 0, .324, .590, .590, .160]
    assert rows[1]["shunt_mv_raw"] == .200  # 4 mA is inside the deadband.
    assert rows[5]["shunt_raw"] == -3000


def test_first_valid_read_initializes_filter():
    before, after = replay([(9600, 0, 0), (9600, -3000, 1)])
    assert (before["ina_ok"], before["current_a"]) == (0, 0)
    assert (after["ina_ok"], after["current_a"]) == (1, -.150)


def test_independent_pwm_and_all_off():
    rows = replay([], ["PWM 128", "MOTOR PWM 90", "PWM 300", "ALL OFF"])
    assert [r["ack"] for r in rows[::2]] == ["PWM", "MOTOR PWM", "PWM", "ALL OFF"]
    assert [(r["q1_pwm"], r["q2_pwm"]) for r in rows[1::2]] == [
        (128, 0), (128, 90), (255, 90), (0, 0)]


if __name__ == "__main__":
    print("  ms  ina_ok    raw_A  filtered_A   power_W")
    for row in replay():
        print(f"{row['t']:4}  {row['ina_ok']:6}  {row['current_a_raw']:7.3f}"
              f"  {row['current_a']:10.3f}  {row['power_w']:8.3f}")
