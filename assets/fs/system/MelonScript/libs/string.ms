# MelonScript standard library: string
# Import with:  import "string"
# Note: MelonScript strings are capped at 96 chars.

# Returns 1 if str starts with prefix, else 0
fn starts_with(str, prefix)
  i = 0
  while i < len(prefix) do
    if at(str, i) != at(prefix, i) then return 0 end
    i = i + 1
  end
  return 1
end

# Repeat a string n times (up to 96 chars)
fn repeat_str(s, n)
  result = ""
  i = 0
  while i < n do
    result = result + s
    i = i + 1
  end
  return result
end

# Right-pad str to width with pad_char
fn pad_right(str, width, pad_char)
  result = str
  while len(result) < width do
    result = result + pad_char
  end
  return result
end

# Left-pad str to width with pad_char
fn pad_left(str, width, pad_char)
  result = str
  while len(result) < width do
    result = pad_char + result
  end
  return result
end
