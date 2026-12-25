import { expect, test } from "bun:test";
import { ahead, read, sum } from "./measure.ts";

test("reads what the meter prints", () => {
  const { frames, cpu } = read("ready 1280x720\r\ncpu 1000000 0.5\r\nframe 1033000 0 1\r\nframe 1066500 960 0\r\n");
  expect(cpu).toEqual([{ at: 1000, used: 0.5 }]);
  expect(frames).toEqual([{ arrived: 1033, shown: 0, black: true }, { arrived: 1066.5, shown: 960, black: false }]);
});

test("delay counts new pictures only, with the clocks compared", () => {
  // The Mac's clock is 1000 ms ahead; every picture is 80 ms old when it comes, and each is seen twice.
  const frames = [0, 33, 66, 266].flatMap((t) => [
    { arrived: 5000 + t, shown: 5000 + t - 80 + 1000, black: false },
    { arrived: 5000 + t + 16, shown: 5000 + t - 80 + 1000, black: false },
  ]);
  const s = sum(frames, 1000);
  expect(s.pictures).toBe(4);
  expect(s.seconds).toBeCloseTo(0.266);
  expect(s.delay).toEqual({ median: 80, p95: 80, worst: 80 });
  expect(s.gaps).toEqual([{ from: 5066, ms: 200 }]);
});

test("black times", () => {
  const frame = (arrived: number, black: boolean) => ({ arrived, shown: black ? 0 : arrived, black });
  expect(sum([frame(0, true), frame(30, true), frame(60, false), frame(90, true), frame(120, false)], 0).black).toEqual([
    { from: 0, ms: 60 },
    { from: 90, ms: 30 },
  ]);
});

test("the quickest answer sets the clocks", () => {
  expect(ahead([{ asked: 0, there: 530, got: 40 }, { asked: 100, there: 602, got: 104 }])).toEqual({ ms: 500, within: 2 });
});
