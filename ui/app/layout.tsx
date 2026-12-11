import type { Metadata } from "next";
import "./globals.css";

export const metadata: Metadata = {
  title: "fujibench",
  description: "A bench of working computers, built from their circuit boards.",
};

export default function RootLayout({ children }: LayoutProps<"/">) {
  return (
    <html lang="en" className="h-full antialiased">
      <body className="h-full">{children}</body>
    </html>
  );
}
