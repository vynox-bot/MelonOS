# MelonScript example file
# Run with:  run /system/MelonScript/examples.ms

# --- Fibonacci ---
fn fib(n)
  if n <= 1 then return n end
  return fib(n - 1) + fib(n - 2)
end

print("Fibonacci sequence:")
for i = 0 to 10 do
  write(str(fib(i)) + " ")
end
print("")

# --- FizzBuzz ---
print("FizzBuzz 1-20:")
for i = 1 to 20 do
  if i % 15 == 0 then
    print("FizzBuzz")
  elif i % 3 == 0 then
    print("Fizz")
  elif i % 5 == 0 then
    print("Buzz")
  else
    print(i)
  end
end

# --- Sum of digits ---
fn sum_digits(n)
  s = 0
  while n > 0 do
    s = s + n % 10
    n = n / 10
  end
  return s
end

print("Sum of digits of 12345: " + str(sum_digits(12345)))

# --- Arrays ---
print("Array demo:")
nums = [10, 20, 30, 40, 50]
print("len=" + str(len(nums)))
print("nums[2]=" + str(nums[2]))
nums[2] = 99
print("after nums[2]=99: " + str(nums))

# Build an array with push
even = []
for i = 0 to 10 do
  if i % 2 == 0 then
    push(even, i)
  end
end
print("even numbers 0-10: " + str(even))

# --- File I/O ---
writefile("/home/user/note.txt", "hello from MelonScript")
content = readfile("/home/user/note.txt")
print("Read back: " + content)
