// What a program can ask of what it's running on. The compiler has their numbers, and runtime.cpp does them.
R(CODE) R(LIMIT) R(SPARE)                            // these aren't calls: where the code is, how low the stack can go, and one to spare
R(stop) R(checkIO)
R(divide) R(modulo)
R(realAdd) R(realSubtract) R(realMultiply) R(realDivide) R(realCompare) R(realFromInt) R(realFromSingle) R(realToSingle) R(realTrunc) R(realRound)
R(copyBytes)
R(stringCopy) R(stringAdd) R(stringAddChar) R(stringCompare) R(stringOfArray)
R(setUnion) R(setDifference) R(setMeet) R(setEqual) R(setWithin) R(setAdd) R(setOfWord)
R(writeString) R(writeInt) R(writeChar) R(writeBool) R(writeReal) R(writeLine) R(writeRecord)
R(readString) R(readInt) R(readChar) R(readReal) R(readLine) R(readRecord)
R(getMem) R(freeMem) R(strInt) R(strReal) R(valInt) R(valReal) R(call) R(line)
