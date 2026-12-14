module.exports = {
  stylesheet: [require("path").join(__dirname, "pdf-md.css")],
  marked_options: { gfm: true },
  pdf_options: {
    format: "A4",
    margin: { top: "20mm", bottom: "20mm", left: "18mm", right: "18mm" },
    printBackground: true,
  },
  launch_options: {
    args: ["--font-render-hinting=medium"],
  },
  md_file_encoding: "utf-8",
};