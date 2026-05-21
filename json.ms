# MelonScript standard library: json
# Import with:  import "json"
# Supports flat JSON objects only (no nested objects/arrays).
# Numbers and bools are returned as strings.
# String cap: 96 chars (MelonScript limit).

# Internal: find index of substring needle in haystack, starting at from.
# Returns -1 if not found.
fn _json_find(haystack, needle, from)
  hl = len(haystack)
  nl = len(needle)
  i = from
  going = 1
  found = 0 - 1
  while going == 1 do
    if i > hl - nl then
      going = 0
    end
    if going == 1 then
      match = 1
      j = 0
      while j < nl do
        if at(haystack, i + j) != at(needle, j) then
          match = 0
        end
        j = j + 1
      end
      if match == 1 then
        found = i
        going = 0
      end
      i = i + 1
    end
  end
  return found
end

# Get the value of a key from a flat JSON object.
# Returns "" if the key is not found.
# Works for string values (quoted) and number/bool/null values.
# Example: json_get("{\"name\":\"melon\",\"n\":3}", "name")  =>  "melon"
# Example: json_get("{\"name\":\"melon\",\"n\":3}", "n")     =>  "3"
fn json_get(s, key)
  needle = "\"" + key + "\":"
  pos = _json_find(s, needle, 0)
  if pos < 0 then return "" end
  pos = pos + len(needle)
  # skip any spaces after the colon
  skipping = 1
  while skipping == 1 do
    if pos >= len(s) then
      skipping = 0
    end
    if skipping == 1 then
      if at(s, pos) == " " then
        pos = pos + 1
      end
      if at(s, pos) != " " then
        skipping = 0
      end
    end
  end
  if at(s, pos) == "\"" then
    # quoted string value
    pos = pos + 1
    result = ""
    going = 1
    while going == 1 do
      if pos >= len(s) then going = 0 end
      if going == 1 then
        ch = at(s, pos)
        if ch == "\"" then
          going = 0
        end
        if going == 1 then
          if ch == "\\" then
            pos = pos + 1
            esc = at(s, pos)
            if esc == "n" then result = result + "\n" end
            if esc == "t" then result = result + "\t" end
            if esc == "\"" then result = result + "\"" end
            if esc == "\\" then result = result + "\\" end
            if esc != "n" then
              if esc != "t" then
                if esc != "\"" then
                  if esc != "\\" then
                    result = result + esc
                  end
                end
              end
            end
          end
          if ch != "\\" then
            result = result + ch
          end
          pos = pos + 1
        end
      end
    end
    return result
  end
  # number / bool / null: read until , } ] or end
  result = ""
  going = 1
  while going == 1 do
    if pos >= len(s) then going = 0 end
    if going == 1 then
      ch = at(s, pos)
      if ch == "," then going = 0 end
      if ch == "}" then going = 0 end
      if ch == "]" then going = 0 end
      if going == 1 then
        result = result + ch
        pos = pos + 1
      end
    end
  end
  return result
end

# Returns 1 if key exists in the JSON object, 0 otherwise.
fn json_has(s, key)
  v = json_get(s, key)
  if len(v) > 0 then return 1 end
  return 0
end
