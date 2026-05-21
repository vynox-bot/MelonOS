# test_import.ms — tests the import system
import "math"
import "string"

print("=== math library ===")
print("abs(-5)      = " + str(abs(-5)))
print("max(3, 7)    = " + str(max(3, 7)))
print("min(3, 7)    = " + str(min(3, 7)))
print("clamp(15,0,10)=" + str(clamp(15, 0, 10)))
print("sign(-99)    = " + str(sign(-99)))

print("=== string library ===")
print(pad_left("42", 6, " "))
print(pad_right("hi", 8, "."))
print(repeat_str("ab", 3))
print(starts_with("hello world", "hello"))
