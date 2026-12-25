# Reference

Written by `lunette doc reference`. Every object also has `close()` and works with `<close>`. A function that waits lets other tasks run meanwhile, and works only inside of a task: not in `table.sort`, `string.gsub`, a finalizer, or a file while `require` runs it.

## async

Tasks, which take turns. While one waits, others run.

### `async.start(run: function, ...: any)` → `Task`

Runs a function as a task of its own, from the next turn on, with these arguments. It goes on also if nobody keeps the task. `close()` ends it where it waits.

### `Task:wait()` → `any?`

Gives what its function returned. Raises its error if it failed, or an error if it was closed. Waits.

## buffer

Memory outside of Lua, for pixels, samples and vertices.

### `buffer.new(kind: string, count: integer)` → `Buffer`, or `nil` and an error

Creates numbers that are all 0. The kind is u8, i16, i32, f32 or f64.

### `Buffer:count()` → `integer`

Says how many numbers it holds.

### `Buffer:get(index: integer)` → `number`

Reads a number. The first has index 1.

### `Buffer:set(index: integer, value: number)`

Writes a number. Integers are rounded toward zero, and must fit.

### `Buffer:fill(value: number)`

Writes the same number everywhere.

### `Buffer:copy(from: Buffer, at?: integer)`

Writes all numbers of another buffer of the same kind, starting at an index.

### `Buffer:bytes()` → `string`

Copies the memory of the buffer into a string.

## log

Messages for the developer, on standard error.

### `log.info(message: string)`

Logs something worth knowing.

### `log.warn(message: string)`

Logs something that is probably wrong.

### `log.error(message: string)`

Logs something that failed.

## time

Waiting and measuring.

### `time.sleep(seconds: number)`

Waits at least this long. Windows adds up to 16 ms. Waits.

### `time.now()` → `number`

Seconds since some moment in the past. Never goes back, so it is right for measuring.

### `time.unix()` → `number`

Seconds since 1970, by the clock of the PC, which can be changed.
