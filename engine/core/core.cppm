// Primäre Schnittstelle des Core-Moduls. Wer `import ngine.core;` schreibt,
// bekommt alle Partitionen auf einmal.
export module ngine.core;

export import :types;
export import :log;
export import :check;
export import :result;
export import :version;
export import :events;
export import :hash;
export import :thread;
