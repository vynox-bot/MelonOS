# MelonScript standard library: math
# Import with:  import "math"

fn abs(x)
  if x < 0 then
    return 0 - x
  end
  return x
end

fn max(a, b)
  if a > b then return a end
  return b
end

fn min(a, b)
  if a < b then return a end
  return b
end

fn clamp(v, lo, hi)
  if v < lo then return lo end
  if v > hi then return hi end
  return v
end

fn sign(x)
  if x > 0 then return 1 end
  if x < 0 then return 0 - 1 end
  return 0
end
