
const chalk = require("chalk");

function banner() {
    console.log();

    console.log(
        chalk.hex("#A78BFA").bold(`
   ███████╗ ██████╗ █████╗ ██╗      ██████╗ ██████╗  █████╗
   ██╔════╝██╔════╝██╔══██╗██║     ██╔═══██╗██╔══██╗██╔══██╗
   ███████╗██║     ███████║██║     ██║   ██║██████╔╝███████║
   ╚════██║██║     ██╔══██║██║     ██║   ██║██╔══██╗██╔══██║
   ███████║╚██████╗██║  ██║███████╗╚██████╔╝██║  ██║██║  ██║
   ╚══════╝ ╚═════╝╚═╝  ╚═╝╚══════╝ ╚═════╝ ╚═╝  ╚═╝╚═╝  ╚═╝
        `)
    );

    console.log(chalk.gray("        Application Capacity Analyzer"));
    console.log();
}

function success(message) {
    console.log(`${chalk.green("✔ Sucess \n")} ${message}`);
}

function error(message) {
    console.error(`${chalk.red("✖ Error \n")} ${message}`);
}

function info(message) {
    console.log(`${chalk.cyan("ℹ Info \n")} ${message}`);
}

module.exports = { banner, success, error, info };
