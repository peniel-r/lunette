# Reference

Written by `lunette doc reference`. Every object also has `close()` and works with `<close>`.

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
