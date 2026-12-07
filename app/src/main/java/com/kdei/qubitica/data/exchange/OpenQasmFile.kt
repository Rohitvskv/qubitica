package com.kdei.qubitica

import java.io.InputStream
import java.io.OutputStream

internal object OpenQasmFile {
    fun read(input: InputStream, title: String): CircuitDocument {
        val source = StringBuilder()
        val buffer = CharArray(4096)
        val reader = input.reader(Charsets.UTF_8)
        while (true) {
            val count = reader.read(buffer)
            if (count < 0) break
            if (source.length + count > OpenQasm.MAX_SOURCE_LENGTH) {
                throw QasmException(1, "Source exceeds ${OpenQasm.MAX_SOURCE_LENGTH} characters")
            }
            source.append(buffer, 0, count)
        }
        return OpenQasm.parse(source.toString(), title)
    }

    fun write(output: OutputStream, source: String) {
        output.write(source.toByteArray(Charsets.UTF_8))
    }
}
